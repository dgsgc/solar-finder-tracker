// ASIAIR mode: moves the mount through the ASIAIR, with no PC and no ST-4 lead.
//
// The ASIAIR's guiding port (4400, PHD2's event server) also takes the ASIAIR app's mount commands, with
// no handshake: scope_goto, scope_move, scope_abort_slew and so on. None of it is documented by ZWO; the
// names come from the public air-control toolkit. NOT YET TRIED ON A REAL ASIAIR: see the plan's tests.
//
// It reuses PC mode's whole flow (Find, the search, calibration by slews, centring, holding) through the
// branches in Mount.ino. The differences:
//   - one TCP connection kept open, one JSON line per request ({"id":n,"method":"...","params":[...]}),
//     with PHD2 events mixed in among the replies (skipped);
//   - no pulse guide: a "pulse" is scope_move at the slowest slew rate, stopped with scope_move ["none"]
//     when its time is up. A move keeps going until it's stopped, so every path stops it: pcService()
//     each loop, Stop, and a fresh connection (in case the last one dropped mid-move);
//   - the move speed isn't known, so calibration measures it with two test moves (east, north), each
//     running until the Sun has moved a few pixels; they also show which way "east" and "north" go;
//   - no side of pier: a meridian flip is caught by the wrong-way check instead.

static WiFiClient airC;
static uint32_t airId = 100;
static bool airMoving = false;
static uint32_t airMoveUntil = 0;
static int airSgnE = 1, airSgnN = 1;  // -1: the ASIAIR's "east" ("north") moves the pointing the other way
static int airSavedRate = -1;          // the slew rate index before the finder set the slowest

bool airMode() { return pc.drive == (uint8_t)Drive::ASIAIR; }
IPAddress airIp() { return al.ip; }  // the ASIAIR's address once the link has opened (0 before)

// Which way the ASIAIR's "east" and "north" go is kept with the calibration (prefs "airsgn").
static void airLoadSigns() {
  static bool loaded = false;
  if (loaded) return;
  loaded = true;
  prefs.begin("solarfinder", true);
  const int v = prefs.getInt("airsgn", 0);
  prefs.end();
  airSgnE = v & 1 ? -1 : 1;
  airSgnN = v & 2 ? -1 : 1;
}

static bool airSend(const char* method, const char* params, uint32_t timeoutMs);
#ifndef SFT_SIM
#include "mdns.h"
#endif
bool airNoAnswer = false;  // the saved address didn't answer: Scan.ino searches the WiFi in case it changed

// ---- Astro Rig Monitor's relay (9 Dec 2026, owner) ----
// The ASIAIR lets only one outside device in besides its app. Astro Rig Monitor (Mac, Windows or Pi) can relay
// any number of tools through its own place: the finder looks for it on the network (mDNS "_arm._tcp"), asks
// GET /api/relay for [{"asiair":"<ip>","4400":<port>,...}], and if one relays this ASIAIR, connects through it.
// No monitor, no match, or the relay doesn't answer: straight to the ASIAIR, as before. Setting "relay": empty =
// look for one, "off" = never, "ip:port" = this one (then the ASIAIR directly if it fails).
static char airRelaySet[48] = "";
static IPAddress airRelayIp;            // found or set; 0 = none
static uint16_t airRelayPort = 0;
static uint16_t airRelayPort47 = 0;     // the relay's port for the ASIAIR's command port 4700 (MountAirShoot.ino)
static uint32_t airRelayAt = 0;         // when it was last looked for (0 = never)
static bool airRelayBad = false;        // the relay didn't answer: direct until the next look
static bool airViaRelay = false;        // the current link goes through the relay

void loadRelay() { prefs.begin("solarfinder", true); prefs.getString("relay", airRelaySet, sizeof(airRelaySet)); prefs.end(); }
void setRelay(const char* v) {
  strlcpy(airRelaySet, v, sizeof(airRelaySet));
  prefs.begin("solarfinder", false); prefs.putString("relay", airRelaySet); prefs.end();
  airRelayAt = 0; airRelayBad = false;
  airC.stop();  // reconnect by the new route
}
const char* relaySetting() { return airRelaySet; }
bool airRelayUsed() { return airViaRelay && airC.connected(); }
String airRelayText() { return airRelayIp.toString() + ":" + airRelayPort; }

static char relayLastReply[72] = "";  // for the log when a monitor doesn't relay this ASIAIR
#ifndef SFT_SIM
// Asks one monitor for its relays; true (and the port) if it relays this ASIAIR's port 4400.
static bool relayAsk(IPAddress mon, uint16_t httpPort, IPAddress air, uint16_t* port, uint16_t* port47) {
  WiFiClient h;
  relayLastReply[0] = 0;
  // The first connections after start-up can be slow (9 Dec 2026: the first try often failed): wait longer, once more.
  if (!h.connect(mon, httpPort, 3000) && !h.connect(mon, httpPort, 3000)) { strlcpy(relayLastReply, "no connection", sizeof(relayLastReply)); return false; }
  h.printf("GET /api/relay HTTP/1.0\r\nHost: %s\r\n\r\n", mon.toString().c_str());
  static char b[1200];
  size_t n = 0;
  const uint32_t until = millis() + 1500;
  while ((int32_t)(until - millis()) > 0 && n < sizeof(b) - 1) {
    if (h.available()) b[n++] = h.read();
    else if (!h.connected()) break;
    else delay(2);
  }
  b[n] = 0;
  h.stop();
  { char* body = strstr(b, "\r\n\r\n"); strlcpy(relayLastReply, body ? body + 4 : b, sizeof(relayLastReply));
    if (strncmp(b, "HTTP/1.1 200", 12) && strncmp(b, "HTTP/1.0 200", 12)) strlcpy(relayLastReply, b, sizeof(relayLastReply)); }
  char want[40];
  snprintf(want, sizeof(want), "\"%s\"", air.toString().c_str());
  for (char* p = strstr(b, "\"asiair\""); p; p = strstr(p + 1, "\"asiair\"")) {
    char* end = strchr(p, '}');
    char* ip = strchr(p + 8, '"');
    if (!end || !ip || ip > end || strncmp(ip, want, strlen(want))) continue;
    char* k = strstr(p, "\"4400\"");
    if (!k || k > end) continue;
    k = strchr(k + 6, ':');
    if (!k) continue;
    const long v = strtol(k + 1, nullptr, 10);
    if (v > 0 && v < 65536) {
      *port = (uint16_t)v;
      *port47 = 0;
      const char* k7 = strstr(p, "\"4700\"");
      if (k7 && k7 < end && (k7 = strchr(k7 + 6, ':'))) { const long v7 = strtol(k7 + 1, nullptr, 10); if (v7 > 0 && v7 < 65536) *port47 = (uint16_t)v7; }
      return true;
    }
  }
  return false;
}
#endif

// Finds the relay for this ASIAIR. A relay found is kept 10 minutes, "none" 1 minute (and forgotten when the
// ASIAIR turns the finder away directly). False: connect directly.
static bool airRelayFind() {
  if (!strcasecmp(airRelaySet, "off")) return false;
  if (airRelayAt && millis() - airRelayAt < ((uint32_t)airRelayIp ? 600000UL : 60000UL)) return (uint32_t)airRelayIp && !airRelayBad;
  airRelayAt = millis() | 1; airRelayBad = false;
  airRelayIp = IPAddress(); airRelayPort = 0; airRelayPort47 = 0;
  if (airRelaySet[0]) {  // set by hand: ip:port
    const char* c = strrchr(airRelaySet, ':');
    IPAddress ip;
    char host[40] = "";
    if (c && c - airRelaySet < (int)sizeof(host)) { memcpy(host, airRelaySet, c - airRelaySet); host[c - airRelaySet] = 0; }
    if (host[0] && ip.fromString(host)) { airRelayIp = ip; airRelayPort = atoi(c + 1); airRelayPort47 = airRelayPort + 300; }  // the monitor's pairs: 14400 / 14700
    return (uint32_t)airRelayIp && airRelayPort;
  }
#ifndef SFT_SIM
  if (WiFi.status() != WL_CONNECTED) return false;
  static bool searched = false;  // the first search after start-up often finds nothing (tried 9 Dec 2026): ask twice
  int n = 0;
  mdns_result_t* all = nullptr;
  runAside([&] {
    for (int k = 0; k < (searched ? 1 : 2) && !all; k++) mdns_query_ptr("_arm", "_tcp", 3000, 8, &all);
    return true;
  });
  searched = true;
  if (!all) logMsg("No Astro Rig Monitor found on the Wi-Fi: connecting to the ASIAIR directly.");
  // A computer with both a cable and WiFi has an address for each, and one may not answer from here (26 Dec 2026: 10 minutes
  // without the mount): try them all.
  bool got = false;
  for (mdns_result_t* r = all; r && !got && !stopAsked; r = r->next) {
    for (mdns_ip_addr_t* q = r->addr; q && !got && !stopAsked; q = q->next) {
      if (q->addr.type != ESP_IPADDR_TYPE_V4) continue;
      n++;
      const IPAddress at(q->addr.u_addr.ip4.addr);
      uint16_t p, p47;
      if (!runAside([&] { return relayAsk(at, r->port, al.ip, &p, &p47); })) {
        logMsg("Astro Rig Monitor at %s:%u doesn't relay the ASIAIR at %s (it said: %.60s).", at.toString().c_str(), r->port, al.ip.toString().c_str(), relayLastReply);
        continue;
      }
      airRelayIp = at; airRelayPort = p; airRelayPort47 = p47;
      logMsg("Found Astro Rig Monitor's relay for the ASIAIR at %s.", airRelayText().c_str());
      got = true;
    }
  }
  if (all && !n) logMsg("Astro Rig Monitor found, but not its address.");
  if (all) mdns_query_results_free(all);
  return got;
#endif
  return false;
}

// The ASIAIR's command port (4700) by the same route as the mount link: the relay's 4700 port when the link
// goes through Astro Rig Monitor and it relays 4700, else the ASIAIR itself.
void airCmdRoute(IPAddress* ip, uint16_t* port) {
  if (airViaRelay && (uint32_t)airRelayIp && airRelayPort47) { *ip = airRelayIp; *port = airRelayPort47; }
}

bool airMoveCut = false;         // the connection dropped during a timed move, and the fresh one stopped it early
static bool airEnding = false;   // ending it on purpose
static uint32_t airAwayAt = 0;   // since when the ASIAIR hasn't answered (0: it does)
int airAwayS() { return airAwayAt ? (int)((millis() - airAwayAt) / 1000) : 0; }

// Keeps the connection open; a fresh one first stops any move left running by a dropped one.
static bool airConnect() {
  if (airC.connected()) return true;
  airC.stop();
  if (!(uint32_t)al.ip) {  // airOpen() hasn't found it yet
    snprintf(al.err, sizeof(al.err), "The ASIAIR isn't connected yet");
    al.open = false;
    return false;
  }
  if (airMoving && !airEnding) airMoveCut = true;
  airViaRelay = false;
  if (airRelayFind()) {
    if (runAside([] { return airC.connect(airRelayIp, airRelayPort, 2000) != 0; })) {
      airViaRelay = true;
      airMoving = false;
      if (airSend("scope_move", "[\"none\"]", 2000) || airC.connected()) return true;
    }
    logMsg("Astro Rig Monitor's relay at %s didn't answer: connecting to the ASIAIR directly.", airRelayText().c_str());
    airRelayBad = true;
    if (!airRelaySet[0]) { airRelayIp = IPAddress(); airRelayAt = millis() | 1; }  // looked for again in a minute, not 10: it may have another address
    airC.stop();
    airViaRelay = false;
  }
  if (stopAsked) return false;
  if (!runAside([] { return airC.connect(al.ip, AIR_PORT, 3000) != 0; })) {
    // Look for a relay again soon, but not on every try: a search holds up the page for some 6 s.
    if (!airRelayIp && millis() - airRelayAt > 20000UL) airRelayAt = 0;
    snprintf(al.err, sizeof(al.err), "No answer from the ASIAIR at %s:%u", al.ip.toString().c_str(), AIR_PORT);
    al.open = false;
    airNoAnswer = true;
    return false;
  }
  airMoving = false;
  airSend("scope_move", "[\"none\"]", 2000);
  return true;
}

// Sends one request and waits for its reply (in alBuf). True when the reply's code is 0.
static bool airSend(const char* method, const char* params, uint32_t timeoutMs) {
  const uint32_t id = ++airId;
  if (params) airC.printf("{\"id\":%lu,\"method\":\"%s\",\"params\":%s}\r\n", (unsigned long)id, method, params);
  else airC.printf("{\"id\":%lu,\"method\":\"%s\"}\r\n", (unsigned long)id, method);
  const uint32_t deadline = millis() + timeoutMs;
  size_t n = 0;
  for (;;) {
    if (!airC.available()) {  // what has arrived is read even if serving the page took it past the time
      if ((int32_t)(deadline - millis()) <= 0 || !airC.connected()) break;
      if (stopAsked) { snprintf(al.err, sizeof(al.err), "%s: stopped", method); return false; }  // Stop pressed: it comes next
      webServe();
      delay(2);
      continue;
    }
    const char ch = airC.read();
    if (ch == '\r') continue;
    if (ch != '\n') { if (n + 1 < sizeof(alBuf)) alBuf[n++] = ch; continue; }
    alBuf[n] = 0;
    n = 0;
    if (strstr(alBuf, "maximum number of connections")) {
      // 9 Dec 2026 (2600MC Air): the ASIAIR allows only a few devices at once (its app, a monitor on a computer...)
      // and turns the next one away with this alert, then closes the connection.
      snprintf(al.err, sizeof(al.err), "The ASIAIR has too many devices connected. Close other apps or computers using it, then try again");
      if (!airViaRelay && !airRelayIp) airRelayAt = 0;  // look for Astro Rig Monitor's relay again next time
      airC.stop();
      return false;
    }
    if (apFind(alBuf, "Event")) continue;  // PHD2 events, pushed unasked
    double rid;
    if (!apNumber(alBuf, "id", &rid) || (uint32_t)rid != id) continue;
    double code = 0;
    apNumber(alBuf, "code", &code);
    if (code != 0) {
      char msg[60] = "";
      apString(alBuf, "error", msg, sizeof(msg));
      snprintf(al.err, sizeof(al.err), "%s: ASIAIR code %d %s", method, (int)code, msg);
      return false;
    }
    return true;
  }
  snprintf(al.err, sizeof(al.err), "%s: no reply from the ASIAIR", method);
  airC.stop();
  return false;
}

static uint32_t airUsedAt = 0;  // last request sent

static bool airCall(const char* method, const char* params = nullptr, uint32_t timeoutMs = 3000) {
  airUsedAt = millis();
  if (stopAsked) { snprintf(al.err, sizeof(al.err), "%s: stopped", method); return false; }
  const bool ok = airConnect() && airSend(method, params, timeoutMs);
  if (ok || strstr(al.err, "code")) airAwayAt = 0;  // a refusal is an answer
  else if (!stopAsked && !airAwayAt) airAwayAt = millis() | 1;
  return ok;
}

// The ASIAIR lets only two devices in, its own app included, and the app gets no priority (monitor chat, 9 Dec
// 2026, ASIAIR Mini and 2600): a finder holding a place while idle can lock the owner's app out. So when nothing
// is running and nothing has been sent for a minute, let go; the next request reconnects by itself.
void airIdleUpdate() {
  if (!airC.connected() || airMoving) return;
  if (millis() - airUsedAt < 60000UL) return;
  if (!(mode == Mode::IDLE || mode == Mode::ERROR) || mcBusy()) return;
  airC.stop();
  logMsg("Idle: let go of the ASIAIR link (it allows few devices); it reconnects when needed.");
}

// The idx-th number of the reply's "result" (an array, or a single number for idx 0).
static bool airNum(int idx, double* v) {
  const char* p = apFind(alBuf, "result");
  if (!p) return false;
  const bool arr = *p == '[';
  if (arr) p++;
  for (int i = 0;; i++) {
    while (*p == ' ') p++;
    char* e;
    const double d = strtod(p, &e);
    if (e == p) return false;
    if (i == idx) { *v = d; return true; }
    if (!arr) return false;
    p = e;
    while (*p == ' ') p++;
    if (*p != ',') return false;
    p++;
  }
}

static bool airBool(bool* v) {
  const char* p = apFind(alBuf, "result");
  if (!p) return false;
  if (*p == '[') p++;
  if (!strncmp(p, "true", 4)) { *v = true; return true; }
  if (!strncmp(p, "false", 5)) { *v = false; return true; }
  double d;
  if (airNum(0, &d)) { *v = d != 0; return true; }
  return false;
}

// The reply's "result" as a string (or the first string of an array).
static bool airStr(char* out, size_t n) {
  const char* p = apFind(alBuf, "result");
  if (!p) return false;
  if (*p == '[') p++;
  return apStringAt(p, out, n);
}

// Finds the ASIAIR, reads its site, and checks it isn't guiding. Fills the shared AlpacaLink (al).
bool airOpen() {
  airLoadSigns();
  al.open = false;
  al.err[0] = 0;
  IPAddress ip;
  if (pc.host[0]) {
    if (!ip.fromString(pc.host) && !runAside([&ip] { return WiFi.hostByName(pc.host, ip) != 0; })) {
      snprintf(al.err, sizeof(al.err), "Can't find the ASIAIR '%s'", pc.host);
      return false;
    }
  } else if (WiFi.status() == WL_CONNECTED) {
    ip = WiFi.gatewayIP();  // on the ASIAIR's own hotspot, the ASIAIR is the gateway
  } else {
    snprintf(al.err, sizeof(al.err), "Join the ASIAIR's Wi-Fi (Second Wi-Fi network), or type the ASIAIR's address");
    return false;
  }
  if ((uint32_t)ip != (uint32_t)al.ip) airC.stop();
  al.ip = ip;
  al.port = AIR_PORT;
  al.dev = 0;
  strlcpy(al.name, "ASIAIR", sizeof(al.name));
  // One missed reply isn't a missing ASIAIR (22 Dec 2026: the first Find of a run gave up on one).
  if (!airCall("scope_get_location") && (webDelay(300), !airCall("scope_get_location"))) return false;
  if (!airNum(0, &al.lat) || !airNum(1, &al.lon)) {
    snprintf(al.err, sizeof(al.err), "Can't read the ASIAIR's site (%.60s)", alBuf);
    return false;
  }
  if (fabs(al.lat) < 0.01 && fabs(al.lon) < 0.01) {
    snprintf(al.err, sizeof(al.err), "The ASIAIR's site is 0, 0 (not set, or lost in a restart): open the ASIAIR app so it sets it");
    return false;
  }
  // Never alongside the ASIAIR's own guiding: the two would fight.
  char st[24];
  if (airCall("get_app_state") && airStr(st, sizeof(st)) && (!strcasecmp(st, "Guiding") || !strcasecmp(st, "Calibrating"))) {
    snprintf(al.err, sizeof(al.err), "The ASIAIR is %s: stop its guiding first", st);
    return false;
  }
  al.eqSys = 1;  // the ASIAIR works in coordinates of date (JNow)
  al.canSlew = al.canPulse = al.canSolar = al.canLunar = true;
  al.canPier = airPier() >= 0;
  if (al.grRa <= 0) al.grRa = al.grDec = 15.041 / 3600.0;  // until calibration measures it: 1x sidereal
  al.open = true;
  return true;
}

// UTC from the ASIAIR's clock, cross-checked with the phone's when there is one.
double airUtc(double phoneUtc) {
  char t[40];
  double u = -1;
  if (airCall("scope_get_time") && airStr(t, sizeof(t))) u = sunParseIsoUtc(t);
  if (u > 0 && phoneUtc > 0 && fabs(u - phoneUtc) > 1800) {
    logMsg("The ASIAIR's clock is %.0f min from the phone's: using the phone's.", (u - phoneUtc) / 60);
    return phoneUtc;
  }
  return u > 0 ? u : phoneUtc;
}

void airYieldReset();
bool airSlew(double raH, double decD) {
  if (airSavedRate >= 0) {  // the slowest rate is for timed moves; give the GoTo the user's own back
    char r[12];
    snprintf(r, sizeof(r), "[%d]", airSavedRate);
    airCall("scope_set_slew_rate", r, 2000);
    airSavedRate = -1;
  }
  char p[64];
  snprintf(p, sizeof(p), "[%.6f,%.5f]", raH, decD);
  airMovingReset();
  airYieldReset();
  return airCall("scope_goto", p, 5000);
}

// Is a slew still running? -1 if it can't tell.
// The AM3N on an ASIAIR Mini (6 Dec 2026) answers scope_is_moving with a string, "none" when still,
// and still said "none" during scope_move nudges, so the pointing is compared between polls as well:
// a change of more than 0.5' (tracking is at the solar rate, so a still mount hardly changes) means moving.
static double airLastRa = -1, airLastDec = 0;
void airMovingReset() { airLastRa = -1; }
bool airPointing(double* ra, double* dec) { return airCall("scope_get_ra_dec") && airNum(0, ra) && airNum(1, dec); }
int airMovingNow() {
  int said = -1;
  if (airCall("scope_is_moving")) {
    bool m;
    char st[24];
    if (airBool(&m)) said = m ? 1 : 0;
    else if (airStr(st, sizeof(st))) said = strcasecmp(st, "none") ? 1 : 0;
  }
  double ra, dec;
  if (!airPointing(&ra, &dec)) return said;
  const bool first = airLastRa < 0;
  const double dRa = fabs(fmod(ra - airLastRa + 36.0, 24.0) - 12.0) * 900.0 * cos(dec * M_PI / 180.0);
  const double dDec = fabs(dec - airLastDec) * 60.0;
  airLastRa = ra, airLastDec = dec;
  if (first) return 1;  // nothing to compare with yet: poll again
  if (dRa > 0.5 || dDec > 0.5) return 1;
  return said < 0 ? 0 : said;
}


// Everything about the mount in one reply (AM3N, seen 22 Dec 2026): where it points, which side of the pier
// ("west" at home and before the meridian), and move_status ("none" when still).
static bool airInfo(double* ra, double* dec, int* pier, bool* moving, double* lst) {
  if (!airCall("scope_get_info", nullptr, 2000)) return false;
  char st[24];
  *pier = !apString(alBuf, "pier_side", st, sizeof(st)) ? -1 : !strcasecmp(st, "east") ? 0 : !strcasecmp(st, "west") ? 1 : -1;
  *moving = apString(alBuf, "move_status", st, sizeof(st)) && st[0] && strcasecmp(st, "none");
  if (!apNumber(alBuf, "sidereal_time", lst)) *lst = -1;
  return apNumber(alBuf, "RA", ra) && apNumber(alBuf, "Dec", dec);
}
int airPier() {
  double ra, dec, lst; int p; bool m;
  return airInfo(&ra, &dec, &p, &m, &lst) ? p : -1;
}
// How far the pointing is past the meridian, deg (negative: still to cross). NAN if it can't tell.
float airPastMeridian() {
  double ra, dec, lst; int p; bool m;
  if (!airInfo(&ra, &dec, &p, &m, &lst) || lst < 0) return NAN;
  return (float)((fmod(lst - ra + 36.0, 24.0) - 12.0) * 15.0);
}

// ---- Someone else moving the mount: a meridian flip or GoTo by the ASIAIR (22 Dec 2026, owner) ----
// While holding, the finder must not fight it: it sends nothing (not even a stop, which would end the flip), waits
// until the mount has been still for AIR_YIELD_STILL_MS (the ASIAIR may slew again to centre), then carries on, after
// calibrating again if the side of the pier changed.
constexpr uint32_t AIR_YIELD_POLL_MS = 1500, AIR_YIELD_STILL_MS = 30000, AIR_YIELD_LOST_MS = 120000;
static struct { double ra = -1, dec = 0; uint32_t at = 0, still = 0; bool on = false; } ay;
void airYieldReset() { ay = {}; }  // also after the finder's own slews: they aren't someone else's
bool airYielding() { return ay.on; }
static uint32_t airOwnUntil = 0;
void airOwnMove() { airOwnUntil = max(1UL, (unsigned long)millis() + 15000UL); }  // a nudge from the page: not followed, so allow it time

// Call at each holding step. now: don't wait for the next poll (the Sun jumped or vanished). True: leave the mount alone.
bool airYield(const SunResult& s, bool now) {
  if (!airMode()) return false;
  if (airOwnUntil) {
    if ((int32_t)(millis() - airOwnUntil) < 0) return false;
    airOwnUntil = 0;
    airYieldReset();
  }
  if (!now && ay.at && millis() - ay.at < AIR_YIELD_POLL_MS) return ay.on;
  double ra, dec, lst; int p; bool moving;
  if (!airInfo(&ra, &dec, &p, &moving, &lst)) { ay.at = millis(); return ay.on; }
  const double d = ay.ra < 0 ? 0 : hypot((fmod(ra - ay.ra + 36.0, 24.0) - 12.0) * 15.0 * cos(dec * M_PI / 180), dec - ay.dec);
  ay.ra = ra; ay.dec = dec; ay.at = millis();
  // The finder's own holding moves are far smaller than 0.1 deg between two looks, and timed.
  const bool other = d > 0.1 || (moving && !airMoving);
  if (!ay.on) {
    if (!other) return false;
    ay.on = true;
    if (airMoving) airStopMove();
    logMsg("The ASIAIR is moving the mount (a meridian flip or a GoTo): leaving it alone until it's still.");
  }
  if (other) { ay.still = millis(); return true; }
  const uint32_t still = millis() - ay.still;
  if (still < AIR_YIELD_STILL_MS) return true;
  if (!s.found || s.partial) {
    if (still < AIR_YIELD_LOST_MS) return true;
    airYieldReset();
    stopFinderf("The ASIAIR moved the mount and %s isn't in view. Stopped: press Find when it's finished.", findBody == SkyBody::SUN ? "the Sun" : bodyThe());
    return true;
  }
  airYieldReset();
  jumpReset();
  if (cal.pier >= 0 && p >= 0 && p != cal.pier) {
    logMsg("Meridian flip done (side of pier now %s): calibrating again.", p == 0 ? "east" : "west");
    pcBeginCal(true);
    return true;
  }
  logMsg("The mount is still again: carrying on.");
  return false;
}

void airStopMove() {
  if (!airMoving) return;
  static uint8_t missed = 0;
  airEnding = true;
  const bool ended = airCall("scope_move", "[\"none\"]", 2000);
  airEnding = false;
  if (ended) { airMoving = false; missed = 0; return; }
  // No answer: the mount may still be moving, so airService() sends it again until it answers.
  if (missed < 255) missed++;
  airMoveUntil = millis() + 100;
  if (missed == 1) logMsg("ASIAIR: no answer to the end of a move (%s): sending it again.", al.err);
  else if (missed % 5 == 0) logMsg("ASIAIR: STILL NO ANSWER, the mount may be moving slowly. Stop it in the ASIAIR app if it is.");
}

// Everything stopped: moves, slews, and the slew rate put back.
void airAbort() {
  if (stopAsked) return;  // Stop was pressed while something else was ending: it does this itself, next
  airMoving = false;
  if (!al.ip || !airConnect()) return;  // never connected, or the ASIAIR can't be reached: don't wait three times
  // The ASIAIR didn't answer a stop on 22 Dec 2026: send it again until it does, then see that the mount is still.
  bool heard = false;
  for (int k = 0; k < 3 && !heard; k++) {
    const bool a = airCall("scope_move", "[\"none\"]", 2000);
    heard = airCall("scope_abort_slew", nullptr, 2000) && a;
  }
  bool still = false;
  airMovingReset();
  for (int k = 0; k < 6 && !still; k++) {
    if (k) webDelay(500);
    still = airMovingNow() == 0;
  }
  airMovingReset();
  if (!still) logMsg("STOP NOT CONFIRMED: the mount may still be moving. Stop it in the ASIAIR app or switch it off.");
  else if (!heard) logMsg("The ASIAIR didn't answer the stop, but the mount is still.");
  if (airSavedRate >= 0) {
    char p[12];
    snprintf(p, sizeof(p), "[%d]", airSavedRate);
    airCall("scope_set_slew_rate", p, 2000);
    airSavedRate = -1;
  }
}

// A timed move, like a guide pulse. dir: Alpaca GuideDirections (0 N, 1 S, 2 E, 3 W).
bool airMove(int dir, uint32_t ms) {
  if (airSavedRate < 0) {
    double r;
    airSavedRate = airCall("scope_get_slew_rate") && airNum(0, &r) ? (int)r : 0;
    if (!airCall("scope_set_slew_rate", "[0]")) return false;
  }
  const bool ns = dir < 2;
  const int sgn = ns ? airSgnN : airSgnE;
  const bool plus = (dir == 0 || dir == 2) == (sgn > 0);
  const char* name = ns ? (plus ? "[\"north\"]" : "[\"south\"]") : (plus ? "[\"east\"]" : "[\"west\"]");
  airMoveCut = false;
  const uint32_t sent = millis();  // timed from the send: WiFi power saving can delay the reply, not the command
  if (!airCall("scope_move", name, 2000)) {
    airMoving = true;  // it may have heard, and only the answer was lost: end the move
    airMoveUntil = millis();
    return false;
  }
  airMoving = true;
  airMoveUntil = sent + ms;
  return true;
}

bool airIsMoving() { return airMoving; }

// Each loop: ends a move when its time is up (and stops one left running past its time).
void airService() {
  if (airMoving && (int32_t)(millis() - airMoveUntil) >= 0) airStopMove();
}

// Solar tracking on. The mode it had before is kept, and Stop puts it back (pcTrackRestore): 11 Dec 2026 an AM3 was
// left on Solar after a Sun run and the night's imaging went wrong. Unreadable, or already Solar: Sidereal.
// The Moon add-on sets Lunar the same way (airTrackSet("Lunar")); the mode found before the first one set is kept.
static char airPrevTrack[16] = "";
static char airTrackName[12] = "";  // the mode the finder set ("" if none)
// The mode the ASIAIR says it's in now, into out (16 bytes). False, and "", if it can't be read.
static bool airTrackMode(char* out) {
  out[0] = 0;
  double idx;
  if (!airCall("scope_get_track_mode") || !apNumber(alBuf, "index", &idx)) return false;  // {"list":["Sidereal","Solar",…],"index":n}
  const char* p = apFind(alBuf, "list");
  if (!p || *p != '[') return false;
  p++;
  for (int i = 0; p && i <= (int)idx; i++) {
    while (*p == ' ' || *p == ',') p++;
    char nm[16];
    if (!apStringAt(p, nm, sizeof(nm))) return false;
    if (i == (int)idx) { strlcpy(out, nm, sizeof(nm)); return true; }
    p = strchr(p + 1, '"');
    if (p) p++;
  }
  return false;
}
void airTrackSet(const char* mode) {
  if (!airTrackName[0]) airTrackMode(airPrevTrack);
  char p[32], low[12];
  snprintf(p, sizeof(p), "[\"%s\"]", mode);
  strlcpy(low, mode, sizeof(low));
  for (char* c = low; *c; c++) *c = tolower(*c);
  if (!airCall("scope_set_track_mode", p)) logMsg("Couldn't set the %s rate: %s", low, al.err);
  else strlcpy(airTrackName, mode, sizeof(airTrackName));
  if (!airCall("scope_set_track_state", "[true]")) logMsg("Couldn't turn tracking on: %s", al.err);
}
void airTrackSolar() { airTrackSet("Solar"); }
void airTrackKeep() { airTrackName[0] = 0; }  // a planet: the rate it set stays, nothing to put back
void airTrackRestore() {
  if (!airTrackName[0]) return;
  char set[12];
  strlcpy(set, airTrackName, sizeof(set));
  airTrackName[0] = 0;
  const char* m = airPrevTrack[0] && strcasecmp(airPrevTrack, set) && strcasecmp(airPrevTrack, "Solar") ? airPrevTrack : "Sidereal";
  char p[32];
  snprintf(p, sizeof(p), "[\"%s\"]", m);
  // Read back: on 26 Dec 2026 the ASIAIR was still on Lunar after a Stop it had said yes to.
  char now[16];
  bool ok = false;
  for (int k = 0; k < 2; k++) {
    ok = airCall("scope_set_track_mode", p);
    if (!ok || !airTrackMode(now) || !strcasecmp(now, m)) break;
    ok = false;
    snprintf(al.err, sizeof(al.err), "it stayed on %s", now);
  }
  if (ok) logMsg("Mount tracking put back to %s.", m);
  else logMsg("Couldn't put the mount's tracking back to %s (%s): set it in the ASIAIR app before imaging.", m, al.err);
}

// Calibration's test moves measured how far the Sun went: keep the speed and which way each name goes.
// moved: arcsec on the sky along the asked direction (negative: it went the other way).
void airSetMoveSpeed(bool northMove, float moved, uint32_t ms, double dec) {
  if (northMove) airSgnN = moved < 0 ? -airSgnN : airSgnN;
  else airSgnE = moved < 0 ? -airSgnE : airSgnE;
  prefs.begin("solarfinder", false);
  prefs.putInt("airsgn", (airSgnE < 0 ? 1 : 0) | (airSgnN < 0 ? 2 : 0));
  prefs.end();
  const double skyAsPerS = fabsf(moved) / (ms / 1000.0);
  // Stored like an Alpaca guide rate: RA in axis degrees per second (the sky speed over cos Dec).
  if (northMove) al.grDec = skyAsPerS / 3600.0;
  else al.grRa = skyAsPerS / 3600.0 / max(0.05, cos(dec * M_PI / 180));
}
