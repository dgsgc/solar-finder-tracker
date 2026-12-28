// INDI mode: moves the mount through an INDI server (StellarMate, Astroberry, KStars/Ekos on a Pi or
// mini PC, possibly ToupTek's StellaVita), port 7624, plain XML (docs/indi-mode.md).
//
// The finder is one more INDI client next to Ekos (INDI allows several). Rather than a second copy of PC
// mode's flow, INDI mode answers PC mode's Alpaca requests itself: alpacaCall() hands each one to
// indiCall(), which reads or sets the matching INDI property and writes an Alpaca-style reply into alBuf.
// So Find, the search, calibration by slews, the pulse check (with MoveAxis as the fallback), the landing
// check, side of pier and the tracking check all work as they do for an ASCOM driver.
//
//   Alpaca                         INDI property (standard telescope names)
//   connected                      CONNECTION (CONNECT / DISCONNECT)
//   sitelatitude, sitelongitude    GEOGRAPHIC_COORD (LAT, LONG 0-360 east)
//   utcdate                        the timestamp on the server's latest message (the rig's clock)
//   equatorialsystem               EQUATORIAL_EOD_COORD (of date), else EQUATORIAL_COORD (J2000)
//   slewtocoordinatesasync         ON_COORD_SET = TRACK, then the coordinates; slewing = state Busy
//   pulseguide                     TELESCOPE_TIMED_GUIDE_NS / _WE (ms)
//   moveaxis                       TELESCOPE_MOTION_NS / _WE at the slowest TELESCOPE_SLEW_RATE
//   tracking, trackingrate         TELESCOPE_TRACK_STATE, TELESCOPE_TRACK_MODE (TRACK_SOLAR)
//   sideofpier                     TELESCOPE_PIER_SIDE (PIER_WEST = 1, PIER_EAST = 0, as ASCOM)
//   atpark, unpark                 TELESCOPE_PARK
//   abortslew                      TELESCOPE_ABORT_MOTION
//   guiderate…                     GUIDE_RATE (x sidereal)
//
// INDI has no discovery: the rig's address (or name, e.g. stellarmate.local) is typed on the page.
// The INDI server only runs while an Ekos profile (or the web manager's) is started.

#include "IndiParse.h"

static WiFiClient inC;
static IndiStore inSt;
static IndiParser inP(&inSt);
static int inDev = -1;                  // the telescope's device index in inSt
static const char* inCoord = "EQUATORIAL_EOD_COORD";
static uint32_t inTsSeq = 0, inTsAt = 0;  // when the latest timestamp arrived
static int inSavedRate = -1;            // the slew rate (element index) before the finder chose the slowest
static uint16_t inPort = INDI_PORT;

bool indiMode() { return pc.drive == (uint8_t)Drive::INDI; }

// Reads whatever the server has sent, for up to ms (0: only what has already arrived).
static void indiPump(uint32_t ms) {
  const uint32_t until = millis() + ms;
  do {
    int n = inC.available();
    while (n-- > 0) {
      const int c = inC.read();
      if (c < 0) break;
      inP.feed((char)c);
    }
    if (inSt.tsSeq != inTsSeq) { inTsSeq = inSt.tsSeq; inTsAt = millis(); }
    if (ms) delay(5);
  } while (ms && (int32_t)(until - millis()) > 0);
}

// Waits (reading the stream) until done() is true or the time runs out.
typedef bool (*IndiCond)(uint32_t arg);
static bool indiWait(uint32_t ms, IndiCond done, uint32_t arg = 0) {
  const uint32_t until = millis() + ms;
  while (true) {
    indiPump(0);
    if (done(arg)) return true;
    if ((int32_t)(until - millis()) <= 0 || !inC.connected()) return false;
    delay(10);
  }
}

static double iv(const char* key, double def = NAN) {
  double v;
  return inDev >= 0 && inSt.get(inDev, key, &v) ? v : def;
}
static bool ihas(const char* prop) { return inDev >= 0 && inSt.has(inDev, prop); }

// Picks the telescope: the first device whose DRIVER_INFO says it's a telescope (interface bit 0), else the
// first with equatorial coordinates (those only appear once a driver is connected).
static int indiPickDevice() {
  for (int d = 0; d < inSt.nd; d++) {
    double ifc;
    if (inSt.get(d, "DRIVER_INFO.DRIVER_INTERFACE", &ifc) && ((long)ifc & 1)) return d;
  }
  for (int d = 0; d < inSt.nd; d++)
    if (inSt.has(d, "EQUATORIAL_EOD_COORD") || inSt.has(d, "EQUATORIAL_COORD")) return d;
  return -1;
}

static void indiChooseCoord() { inCoord = ihas("EQUATORIAL_EOD_COORD") || !ihas("EQUATORIAL_COORD") ? "EQUATORIAL_EOD_COORD" : "EQUATORIAL_COORD"; }

// Connects to the server if needed and reads every property. A fresh connection starts a fresh store.
static bool indiLink() {
  if (inC.connected()) return true;
  inC.stop();
  if (!inC.connect(al.ip, inPort, 3000)) {
    snprintf(al.err, sizeof(al.err), "No INDI server at %s:%u. Is the rig's Ekos (or INDI) profile started?", al.ip.toString().c_str(), inPort);
    al.open = false;
    return false;
  }
  inSt.clear();
  inP.reset();
  inDev = -1;
  inSavedRate = -1;
  inC.printf("<getProperties version=\"1.7\"/>\n");
  indiWait(3000, [](uint32_t) { return indiPickDevice() >= 0 && inSt.has(indiPickDevice(), "CONNECTION"); });
  indiPump(300);  // the rest of the definitions
  inDev = indiPickDevice();
  if (inDev < 0) {
    snprintf(al.err, sizeof(al.err), "The INDI server at %s has no mount. Start the mount's driver in Ekos (or the INDI web manager).",
             al.ip.toString().c_str());
    inC.stop();
    al.open = false;
    return false;
  }
  indiChooseCoord();
  return true;
}

static void sendSwitch(const char* prop, const char* on, const char* off = nullptr) {
  inC.printf("<newSwitchVector device=\"%s\" name=\"%s\">\n<oneSwitch name=\"%s\">On</oneSwitch>\n", inSt.dev[inDev], prop, on);
  if (off) inC.printf("<oneSwitch name=\"%s\">Off</oneSwitch>\n", off);
  inC.printf("</newSwitchVector>\n");
}

static void sendAllOff(const char* prop, const char* a, const char* b) {
  inC.printf("<newSwitchVector device=\"%s\" name=\"%s\">\n<oneSwitch name=\"%s\">Off</oneSwitch>\n<oneSwitch name=\"%s\">Off</oneSwitch>\n</newSwitchVector>\n",
             inSt.dev[inDev], prop, a, b);
}

static void sendNumbers(const char* prop, const char* a, double va, const char* b, double vb) {
  inC.printf("<newNumberVector device=\"%s\" name=\"%s\">\n<oneNumber name=\"%s\">%.7g</oneNumber>\n<oneNumber name=\"%s\">%.7g</oneNumber>\n</newNumberVector>\n",
             inSt.dev[inDev], prop, a, va, b, vb);
}

// The slew rate: which element is on now, and setting one by index.
static int slewRateNow() {
  double v;
  for (int i = 0; inSt.element(inDev, "TELESCOPE_SLEW_RATE", i, nullptr, &v); i++)
    if (v > 0.5) return i;
  return -1;
}
static void setSlewRate(int idx) {
  const char* name;
  if (idx >= 0 && inSt.element(inDev, "TELESCOPE_SLEW_RATE", idx, &name, nullptr)) sendSwitch("TELESCOPE_SLEW_RATE", name);
}
static void restoreSlewRate() {
  if (inSavedRate >= 0) setSlewRate(inSavedRate);
  inSavedRate = -1;
}

// Finds the server and the mount. The rest (connecting the driver, reading the site…) is PC mode's own
// pcOpen(), through indiCall().
bool indiOpen() {
  al.err[0] = 0;
  if (!pc.host[0]) {
    snprintf(al.err, sizeof(al.err), "Type the rig's address (or name, e.g. stellarmate.local) under Settings, Mount and Wi-Fi");
    return false;
  }
  char host[40];
  strlcpy(host, pc.host, sizeof(host));
  inPort = INDI_PORT;
  char* colon = strchr(host, ':');
  if (colon) { *colon = 0; inPort = (uint16_t)constrain(atoi(colon + 1), 1, 65535); }
  IPAddress ip;
  if (!ip.fromString(host) && !WiFi.hostByName(host, ip)) {
    snprintf(al.err, sizeof(al.err), "Can't find the rig '%s'", host);
    return false;
  }
  if ((uint32_t)ip != (uint32_t)al.ip || al.port != inPort) inC.stop();
  al.ip = ip;
  al.port = inPort;
  al.dev = 0;
  if (!indiLink()) return false;
  strlcpy(al.name, inSt.dev[inDev], sizeof(al.name));
  return true;
}

// The Alpaca parameter "key=value" from a form body, as a number.
static bool formNum(const char* params, const char* key, double* v) {
  if (!params) return false;
  const size_t kl = strlen(key);
  for (const char* p = params; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : nullptr) {
    if (!strncasecmp(p, key, kl) && p[kl] == '=') {
      const char* s = p + kl + 1;
      if (!strncasecmp(s, "true", 4)) { *v = 1; return true; }
      if (!strncasecmp(s, "false", 5)) { *v = 0; return true; }
      char* e;
      *v = strtod(s, &e);
      return e != s;
    }
  }
  return false;
}

static bool inReply(const char* value) {
  snprintf(alBuf, sizeof(alBuf), "{\"Value\":%s,\"ErrorNumber\":0,\"ErrorMessage\":\"\"}", value);
  return true;
}
static bool inReplyNum(double v) {
  char b[32];
  snprintf(b, sizeof(b), "%.8g", v);
  return inReply(b);
}
static bool inReplyBool(bool v) { return inReply(v ? "true" : "false"); }
static bool inFail(const char* what, const char* why) {
  snprintf(al.err, sizeof(al.err), "%s: %s", what, why);
  alBuf[0] = 0;
  return false;
}

// One PC mode request, answered from INDI. Returns true with an Alpaca-style reply in alBuf, or false with
// al.err set, like alpacaCall().
bool indiCall(const char* method, const char* what, const char* params, uint32_t timeoutMs) {
  if (!indiLink()) return false;
  indiPump(0);
  const bool put = !strcmp(method, "PUT");
  if (!put) {
    if (!strcmp(what, "connected")) return inReplyBool(iv("CONNECTION.CONNECT", 0) > 0.5);
    if (!strcmp(what, "sitelatitude")) {
      const double v = iv("GEOGRAPHIC_COORD.LAT");
      return isnan(v) ? inFail(what, "the mount has no GEOGRAPHIC_COORD") : inReplyNum(v);
    }
    if (!strcmp(what, "sitelongitude")) {
      double v = iv("GEOGRAPHIC_COORD.LONG");
      if (isnan(v)) return inFail(what, "the mount has no GEOGRAPHIC_COORD");
      return inReplyNum(v > 180 ? v - 360 : v);
    }
    if (!strcmp(what, "utcdate")) {
      if (inSt.lastTs <= 0) return inFail(what, "no time from the INDI server");
      const double u = inSt.lastTs + (millis() - inTsAt) / 1000.0;
      const long days = (long)floor(u / 86400);
      const long sec = (long)(u - days * 86400.0);
      // Days since 1970 to a date (Howard Hinnant's civil_from_days).
      long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
      const long doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
      const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
      const long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
      char b[40];
      snprintf(b, sizeof(b), "\"%04ld-%02ld-%02ldT%02ld:%02ld:%02ld\"", y, m, d, sec / 3600, sec / 60 % 60, sec % 60);
      return inReply(b);
    }
    if (!strcmp(what, "equatorialsystem")) return inReplyNum(!strcmp(inCoord, "EQUATORIAL_EOD_COORD") ? 1 : 2);
    if (!strcmp(what, "canslewasync")) return inReplyBool(ihas(inCoord));
    if (!strcmp(what, "canpulseguide")) return inReplyBool(ihas("TELESCOPE_TIMED_GUIDE_NS") && ihas("TELESCOPE_TIMED_GUIDE_WE"));
    if (!strcmp(what, "trackingrates")) {
      const bool sol = !isnan(iv("TELESCOPE_TRACK_MODE.TRACK_SOLAR")), lun = !isnan(iv("TELESCOPE_TRACK_MODE.TRACK_LUNAR"));
      return inReply(sol && lun ? "[0,1,2]" : sol ? "[0,2]" : lun ? "[0,1]" : "[0]");
    }
    if (!strcmp(what, "sideofpier")) {
      if (!ihas("TELESCOPE_PIER_SIDE")) return inFail(what, "the mount has no TELESCOPE_PIER_SIDE");
      return inReplyNum(iv("TELESCOPE_PIER_SIDE.PIER_WEST", 0) > 0.5 ? 1 : iv("TELESCOPE_PIER_SIDE.PIER_EAST", 0) > 0.5 ? 0 : -1);
    }
    if (!strncmp(what, "canmoveaxis", 11)) {
      const bool ra = strstr(what, "Axis=0") != nullptr;
      return inReplyBool(ihas(ra ? "TELESCOPE_MOTION_WE" : "TELESCOPE_MOTION_NS") && ihas("TELESCOPE_SLEW_RATE"));
    }
    if (!strcmp(what, "guideraterightascension") || !strcmp(what, "guideratedeclination")) {
      const double x = iv(what[9] == 'r' ? "GUIDE_RATE.GUIDE_RATE_WE" : "GUIDE_RATE.GUIDE_RATE_NS");
      return isnan(x) || x <= 0 ? inFail(what, "the mount has no GUIDE_RATE") : inReplyNum(x * 15.041 / 3600.0);
    }
    if (!strcmp(what, "slewing")) return inReplyBool(inSt.state(inDev, inCoord) == 2);
    if (!strcmp(what, "rightascension") || !strcmp(what, "declination")) {
      char k[40];
      snprintf(k, sizeof(k), "%s.%s", inCoord, what[0] == 'r' ? "RA" : "DEC");
      const double v = iv(k);
      return isnan(v) ? inFail(what, "no coordinates from the mount") : inReplyNum(v);
    }
    if (!strcmp(what, "tracking")) {
      if (!ihas("TELESCOPE_TRACK_STATE")) return inReplyBool(true);  // older drivers: always tracking
      return inReplyBool(iv("TELESCOPE_TRACK_STATE.TRACK_ON", 0) > 0.5);
    }
    if (!strcmp(what, "atpark")) return inReplyBool(iv("TELESCOPE_PARK.PARK", 0) > 0.5);
    return inFail(what, "not available over INDI");
  }

  double v = 0;
  if (!strcmp(what, "connected")) {
    const bool on = formNum(params, "Connected", &v) && v > 0.5;
    sendSwitch("CONNECTION", on ? "CONNECT" : "DISCONNECT", on ? "DISCONNECT" : "CONNECT");
    if (!on) return inReply("null");
    const bool ok = indiWait(timeoutMs, [](uint32_t) { return iv("CONNECTION.CONNECT", 0) > 0.5 && (ihas("EQUATORIAL_EOD_COORD") || ihas("EQUATORIAL_COORD")); });
    indiPump(500);  // the newly defined properties
    indiChooseCoord();
    return ok ? inReply("null") : inFail(what, inSt.state(inDev, "CONNECTION") == 3 ? "the mount's driver couldn't connect (check its port in Ekos)" : "the mount's driver didn't connect in time");
  }
  if (!strcmp(what, "unpark")) {
    if (!ihas("TELESCOPE_PARK")) return inReply("null");
    sendSwitch("TELESCOPE_PARK", "UNPARK", "PARK");
    const bool ok = indiWait(timeoutMs, [](uint32_t) { return iv("TELESCOPE_PARK.PARK", 0) < 0.5 && inSt.state(inDev, "TELESCOPE_PARK") != 2; });
    return ok ? inReply("null") : inFail(what, "the mount didn't unpark");
  }
  if (!strcmp(what, "tracking")) {
    if (!ihas("TELESCOPE_TRACK_STATE")) return inReply("null");
    const bool on = formNum(params, "Tracking", &v) && v > 0.5;
    sendSwitch("TELESCOPE_TRACK_STATE", on ? "TRACK_ON" : "TRACK_OFF", on ? "TRACK_OFF" : "TRACK_ON");
    return inReply("null");
  }
  if (!strcmp(what, "trackingrate")) {
    formNum(params, "TrackingRate", &v);
    const char* m = v == 2 ? "TRACK_SOLAR" : v == 1 ? "TRACK_LUNAR" : "TRACK_SIDEREAL";
    char k[48];
    snprintf(k, sizeof(k), "TELESCOPE_TRACK_MODE.%s", m);
    if (isnan(iv(k))) return inFail(what, "the mount doesn't offer that rate");
    sendSwitch("TELESCOPE_TRACK_MODE", m);
    return inReply("null");
  }
  if (!strcmp(what, "slewtocoordinatesasync")) {
    double ra, dec;
    if (!formNum(params, "RightAscension", &ra) || !formNum(params, "Declination", &dec)) return inFail(what, "bad coordinates");
    restoreSlewRate();  // the user's own rate for GoTos
    if (ihas("ON_COORD_SET")) sendSwitch("ON_COORD_SET", "TRACK");
    const uint16_t before = inSt.updates(inDev, inCoord);
    sendNumbers(inCoord, "RA", ra, "DEC", dec);
    // The driver answers with the coordinates' new state: Busy (slewing), Ok (there already) or Alert (refused).
    indiWait(2000, [](uint32_t b) { return inSt.updates(inDev, inCoord) != (uint16_t)b; }, before);
    if (inSt.state(inDev, inCoord) == 3) return inFail(what, "the mount refused the slew (parked, or beyond a limit?)");
    return inReply("null");
  }
  if (!strcmp(what, "abortslew")) {
    if (ihas("TELESCOPE_ABORT_MOTION")) sendSwitch("TELESCOPE_ABORT_MOTION", "ABORT");
    restoreSlewRate();
    return inReply("null");
  }
  if (!strcmp(what, "pulseguide")) {
    double dir = 0, ms = 0;
    formNum(params, "Direction", &dir);
    formNum(params, "Duration", &ms);
    const int d = (int)dir;
    if (!ihas(d < 2 ? "TELESCOPE_TIMED_GUIDE_NS" : "TELESCOPE_TIMED_GUIDE_WE")) return inFail(what, "the mount has no timed guide pulses");
    if (d < 2) sendNumbers("TELESCOPE_TIMED_GUIDE_NS", "TIMED_GUIDE_N", d == 0 ? ms : 0, "TIMED_GUIDE_S", d == 1 ? ms : 0);
    else sendNumbers("TELESCOPE_TIMED_GUIDE_WE", "TIMED_GUIDE_W", d == 3 ? ms : 0, "TIMED_GUIDE_E", d == 2 ? ms : 0);
    return inReply("null");
  }
  if (!strcmp(what, "moveaxis")) {
    double axis = 0, rate = 0;
    formNum(params, "Axis", &axis);
    formNum(params, "Rate", &rate);
    const bool ra = axis < 0.5;
    const char* prop = ra ? "TELESCOPE_MOTION_WE" : "TELESCOPE_MOTION_NS";
    if (!ihas(prop)) return inFail(what, "the mount has no motion control");
    if (rate == 0) {
      if (ra) sendAllOff(prop, "MOTION_WEST", "MOTION_EAST");
      else sendAllOff(prop, "MOTION_NORTH", "MOTION_SOUTH");
      return inReply("null");
    }
    // Timed moves at the slowest rate; calibration measures the speed (INDI rates are only names).
    if (inSavedRate < 0) {
      inSavedRate = slewRateNow();
      if (inSavedRate < 0) inSavedRate = 0;
      setSlewRate(0);
    }
    if (ra) sendSwitch(prop, rate > 0 ? "MOTION_WEST" : "MOTION_EAST", rate > 0 ? "MOTION_EAST" : "MOTION_WEST");
    else sendSwitch(prop, rate > 0 ? "MOTION_NORTH" : "MOTION_SOUTH", rate > 0 ? "MOTION_SOUTH" : "MOTION_NORTH");
    return inReply("null");
  }
  return inFail(what, "not available over INDI");
}

// Each loop: keeps up with the server's updates (it drops clients that fall too far behind).
void indiService() {
  if (inC.connected()) indiPump(0);
}
