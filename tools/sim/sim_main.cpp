// Pretend mount: runs the finder's real firmware (merged by arduino-cli, see run.sh) on the Mac against a
// simulated mount, camera and Sun, with simulated time. Each scenario is one fresh run of the firmware.
//
//   ./run.sh            all scenarios, a table of results
//   ./run.sh NAME -v    one scenario with the finder's log
//
// The mount model, in the finder camera's picture:
//   RA and DEC each move the Sun along their own direction in the picture (any camera rotation, and
//   mirrored when the camera is on the other side of the pier). Guide speeds are a fraction of
//   sidereal, and RA- can differ from RA+ (on many mounts RA- just slows tracking).
//   DEC has backlash: after a reversal the motor turns this many arcseconds before the mount moves.
//   Tracking isn't perfect: a steady drift on each axis (polar alignment) and periodic error in RA.
//   Seeing makes the Sun's centre jitter a little from frame to frame.
// Events can bump the mount (a jump), or flip it (meridian flip: the picture turns 180 degrees).

#include "merged_sketch.cpp"
#include <random>
#include <zlib.h>

// ---------------- The stand-ins' global objects ----------------
uint64_t simUs = 0;
int simPinLevel[64];
bool simEcho = false;
SimSerial Serial;
EspClass ESP;
WiFiClass WiFi;
UpdateClass Update;
std::map<std::string, std::vector<uint8_t>> simPrefs;
St4* St4::instance = nullptr;

// Panel.ino (the OLED) isn't built for the sim: these stand in for it.
void panelBegin() {}
void panelUpdate() {}
int panelType() { return 0; }
bool panelFlip() { return false; }
bool panelFound() { return false; }
const uint8_t* panelBuffer() { return nullptr; }
void panelConfigure(int, bool) {}
void panelPress(bool) {}
void panelDemo(int) {}
void panelKnob(int) {}
// Scan.ino (WiFi and ASIAIR scans for the page) isn't built either: it needs lwIP sockets.
void scanUpdate() {}
void handleScan() {}
bool airRelocating() { return false; }
int airRelocatePct() { return -1; }
void panelKnobPush() {}

// ---------------- The pretend world ----------------
struct World {
  // Optics: the finder's real numbers (15.2 mm lens on an OV2640 at 320 px).
  double pxArcsec = 0;           // arcsec per pixel, from the firmware's own formula
  // Mount
  double rotDeg = 30;            // camera rotation: direction of RA+ in the picture
  int mirror = 1;                // -1: DEC+ on the other side (camera seen from the other side of the pier)
  double raPlusX = 0.5, raMinusX = 0.5, decX = 0.5;  // guide speeds, x sidereal
  bool decWired = true;          // false: no DEC drive (a tracker)
  double decBacklashArcsec = 0;  // play in the DEC gears
  double driftRa = 0, driftDec = 0;  // arcsec/s
  double peArcsec = 0, pePeriodS = 480;  // RA periodic error (amplitude, period)
  double seeingPx = 0.15;        // frame-to-frame jitter of the centre (1 sigma)
  // State
  double ra = 0, decGear = 0, decOut = 0;  // arcsec moved since the start
  double baseX = 160, baseY = 120;          // where the Sun is with the mount at 0
  bool inView = true;
  bool cloud = false;              // the Sun hidden from the finder (cloud)
  double followAgoS = -1;          // the finder's note that it was following the Sun, this long ago (-1: none)
  std::mt19937 rng{7};
  // PC mode: a pretend ASCOM mount behind a pretend Alpaca server (simAlpacaHandle).
  bool pc = false;
  double lat = 51.5, lon = -0.12;    // the driver's site
  double epoch0 = 0;                 // unix time (UTC) at the start of the run
  double airHorizonDeg = -90;         // ASIAIR: a GoTo below this altitude is answered OK but the mount stays put
  double alignE = 2.0, alignN = -1.5;  // deg on the sky: where the mount really points, minus where it thinks
  double bRa = 0, bDec = 90;         // where the mount thinks it points: home (the pole) at the start
  double reportRateX = 0.5;          // the guide rate the driver reports (the true one is raPlusX / decX)
  double slewDegS = 3.0;             // slew speed
  int pier = 1;                      // side of pier: 0 east, 1 west
  bool pulsesIgnored = false;        // guide pulses accepted but nothing moves (the ZWO AM driver, 6 Dec 2026)
  bool canMoveAxis = true;
  bool canPulse = true;              // false: CanPulseGuide false
  bool pulsesRefused = false;        // pulseguide answers an error (EQMOD set to guide through the ST-4 port)
  int pulseDecRevPier = -1;          // on this side of pier, "north" pulses go south (EQMOD's simulator, pier west)
  bool noSolarRate = false;          // TrackingRates without solar (EQMOD)
  int trackRate = 0;                 // the mount's tracking rate (0 sidereal, 2 solar): Alpaca and the ASIAIR
  bool slewsIgnored = false;         // slews accepted but nothing moves (GSServer with ASCOM turned off through its SkyApi)
  bool moveAxisReplacesTracking = false;  // RA MoveAxis rate replaces tracking (east and west speeds differ)
  double maRateX = 1.0;              // MoveAxis speed per asked rate (the ZWO driver didn't match the rate)
  int maAxis = -1; double maRate = 0; // MoveAxis running: axis, deg/s (+ = north / west on the axis)
  bool pierUnknownAtHome = false;    // -1 until the first slew (the ZWO AM driver, 6 Dec 2026)
  bool slewed = false;
  bool slewing = false;
  double sRa0 = 0, sDec0 = 0, sDRa = 0, sDDec = 0, sT0 = 0, sT1 = 0;
  int pulseDir = -1;                 // Alpaca GuideDirections: 0 N, 1 S, 2 E, 3 W
  double pulseEnd = 0;
  bool tracking = false;
  int slews = 0, requests = 0;
  // ASIAIR mode: the ASIAIR's scope_move at a slew rate index (0 = slowest)
  int moveDir = -1;                  // 0 N, 1 S, 2 E, 3 W (as the mount really moves), -1 none
  int slewIdx = 4;
  double airRateX = 1.0;             // speed at index 0, x sidereal (axis)
  double airDecRateX = 0;            // DEC's speed at index 0 if different (the AM3N: about 8x, 6 Dec 2026)
  bool airSwapE = false, airSwapN = false;  // the ASIAIR's "east" / "north" go the other way
  bool airGuiding = false;           // the ASIAIR is guiding: the finder must refuse
  bool airGotoFault = false;
  // Main camera (the main camera check): its sub, and how it sits against the finder.
  int mainMode = 0;                  // 0 none; 1 the ASIAIR takes subs on its own; 2 the user takes one when asked;
                                     // 3 the user answers on the page (PC, INDI, ST-4);
                                     // 4 visual: answers about the eyepiece, then centres it with the arrows
  bool mainAnswers = false;          // modes 1, 2: the user also answers Yes / No on the page (else only the subs decide)
  bool mainAnswerFirst = false;      // ...as soon as the sub is taken, before the finder has read it
  bool mainKey = false;              // mode 2: the user has uploaded the ASIAIR key: the finder takes the Previews itself
  double mainExpS = 0.1;             // the Preview exposure set in the ASIAIR app
  double mainExpLater = 0;           // after the finder's first Preview the app's exposure becomes this (left on a long one)
  double mainExpLo = 0, mainExpHi = 1e9;  // exposures (s) at which the Sun shows in a Preview; outside, it's blank
  uint32_t mainLearnUs = 0;          // the exposure the finder should have learned by the end (0: don't check)
  double mainExpEnd = 0;             // the app's exposure at the end (put back), 0: don't check
  double mainEvery = 3;              // mode 1: a sub this often (s)
  int mainW = 1280, mainH = 960;
  double mainFieldArcmin = 60;       // the sub's width on the sky
  double mainRot = 70;               // deg: how the main camera is turned against the finder
  int mainFlip = 1;                  // -1: mirrored (a diagonal)
  double mainOffE = 10, mainOffN = -6;  // arcmin: where the main camera's middle points, from the finder's middle
  bool mainZip = false;              // the sub comes in a ZIP (deflated), as the ASIAIR sometimes sends it
  int mainCropW = 0, mainCropH = 0, mainCropX = 0, mainCropY = 0;  // after the first sub: a cropped area (Focus/Video mode)
  bool serverDown = false;           // INDI mode: no INDI server running (no Ekos profile started)         // every scope_goto refused (code 300), as air-control saw on an AM5N
  // Starts a slew; false if the target is below the horizon.
  bool startSlew(double ra, double dec, double t) {
    if (altOf(ra, dec, t) < 0) return false;
    slewed = true;
    sRa0 = bRa; sDec0 = bDec;
    sDRa = fmod(ra - bRa + 36.0, 24.0) - 12.0;
    sDDec = dec - bDec;
    const double dist = hypot(sDRa * 15 * cosd((dec + bDec) / 2), sDDec);
    sT0 = t; sT1 = t + 1.0 + dist / slewDegS;
    slewing = true;
    pulseDir = -1; moveDir = -1;
    slews++;
    return true;
  }
  static double cosd(double d) { return std::max(0.05, cos(d * M_PI / 180)); }
  // Where the mount really points (hours, deg).
  void actual(double* ra, double* dec) const {
    *dec = bDec + alignN;
    *ra = bRa + alignE / 15.0 / cosd(*dec);
  }
  // Altitude of a point (hours, deg) at sim time t.
  double altOf(double raH, double decD, double t) const {
    const double n = (epoch0 + t) / 86400.0 + 2440587.5 - 2451545.0;
    const double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0);
    const double ha = (gmst + lon - raH * 15) * M_PI / 180, la = lat * M_PI / 180, de = decD * M_PI / 180;
    return asin(sin(la) * sin(de) + cos(la) * cos(de) * cos(ha)) * 180 / M_PI;
  }
  // Where the Sun's centre is in the picture now.
  void pos(double* x, double* y) const {
    const double t = simUs / 1e6;
    if (pc) {
      // The Sun's offset from where the mount really points: u east, v north (arcsec). A pointing
      // move west (RA+) adds to u, north (DEC+) takes from v: the same picture axes as ST-4 mode.
      const SunPos s = sunPosition(epoch0 + t, lat, lon, false);
      double ra, dec;
      actual(&ra, &dec);
      const double dra = fmod(s.raHours - ra + 36.0, 24.0) - 12.0;
      const double u = dra * 15 * 3600 * cosd(dec) + driftRa * t + peArcsec * sin(2 * M_PI * t / pePeriodS);
      const double v = (s.decDeg - dec) * 3600 - driftDec * t;
      const double a = rotDeg * M_PI / 180;
      *x = frameW / 2.0 + (u * cos(a) + mirror * v * sin(a)) / pxArcsec;
      *y = frameH / 2.0 + (u * sin(a) - mirror * v * cos(a)) / pxArcsec;
      return;
    }
    const double r = ra + driftRa * t + peArcsec * sin(2 * M_PI * t / pePeriodS);
    const double d = decOut + driftDec * t;
    const double a = rotDeg * M_PI / 180;
    *x = baseX + (r * cos(a) - mirror * d * sin(a)) / pxArcsec;
    *y = baseY + (r * sin(a) + mirror * d * cos(a)) / pxArcsec;
  }
  void step(double dt) {
    if (pc) {
      const double t = simUs / 1e6;
      if (slewing) {
        double f = (t - sT0) / (sT1 - sT0);
        if (f >= 1) { f = 1; slewing = false; }
        bRa = fmod(sRa0 + f * sDRa + 48.0, 24.0);
        bDec = sDec0 + f * sDDec;
      }
      // Guide pulses and moves turn the axes at their rate: in RA that's cos(Dec) less on the sky.
      int dir = -1;
      double rateX = 0;
      if (pulseDir >= 0) {
        if (t >= pulseEnd) pulseDir = -1;
        else { dir = pulseDir; rateX = pulseDir < 2 ? decX : raPlusX; }
      }
      if (maAxis == 1) bDec -= maRate * maRateX * dt;  // + on the DEC axis lowers Dec here (as on the AM3N, pier west)
      if (maAxis == 0) {
        double r = maRate * maRateX;  // + turns the RA axis west (with tracking): RA falls
        if (moveAxisReplacesTracking) r -= 15.041 / 3600;  // tracking stops while it moves
        bRa = fmod(bRa - r / 15.0 * dt + 48.0, 24.0);
      }
      if (moveDir >= 0) { dir = moveDir; rateX = slewIdx != 0 ? 8.0 : (dir < 2 && airDecRateX > 0 ? airDecRateX : airRateX); }
      if (dir >= 0) {
        const double deg = rateX * 15.04 / 3600 * dt;
        if (dir == 0) bDec += deg;
        else if (dir == 1) bDec -= deg;
        else bRa = fmod(bRa + (dir == 2 ? 1 : -1) * deg / 15.0 + 24.0, 24.0);
      }
      return;
    }
    St4* s = St4::instance;
    if (!s) return;
    s->simTick();
    const double sid = 15.04;
    if (s->simOn(St4::RA_PLUS)) ra += raPlusX * sid * dt;
    if (s->simOn(St4::RA_MINUS)) ra -= raMinusX * sid * dt;
    if (decWired) {
      if (s->simOn(St4::DEC_PLUS)) decGear += decX * sid * dt;
      if (s->simOn(St4::DEC_MINUS)) decGear -= decX * sid * dt;
    }
    const double half = decBacklashArcsec / 2;
    if (decGear - decOut > half) decOut = decGear - half;
    if (decGear - decOut < -half) decOut = decGear + half;
  }
} W;

// ---------------- Pretend Alpaca server (PC mode) ----------------
bool simAlpacaUp = false;
static std::string httpReply(const std::string& json) {
  return "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n" + json;
}
static std::string alpacaValue(const std::string& v) {
  return httpReply("{\"Value\":" + v + ",\"ClientTransactionID\":1,\"ServerTransactionID\":1,\"ErrorNumber\":0,\"ErrorMessage\":\"\"}");
}
static std::string alpacaOk() { return httpReply("{\"ClientTransactionID\":1,\"ServerTransactionID\":1,\"ErrorNumber\":0,\"ErrorMessage\":\"\"}"); }
static std::string alpacaErr(int n, const char* m) {
  char b[200];
  snprintf(b, sizeof b, "{\"ClientTransactionID\":1,\"ServerTransactionID\":1,\"ErrorNumber\":%d,\"ErrorMessage\":\"%s\"}", n, m);
  return httpReply(b);
}
static std::string num(double v) { char b[40]; snprintf(b, sizeof b, "%.8f", v); return b; }
static const char* tf(bool b) { return b ? "true" : "false"; }

std::string simAlpacaHandle(const std::string& r) {
  W.requests++;
  const size_t p0 = r.find(' ') + 1, p1 = r.find(' ', p0);
  const std::string method = r.substr(0, p0 - 1);
  std::string path = r.substr(p0, p1 - p0);
  const size_t qi = path.find('?');
  if (qi != std::string::npos) path = path.substr(0, qi);
  std::map<std::string, std::string> par;
  const size_t bi = r.find("\r\n\r\n");
  if (bi != std::string::npos) {
    std::string body = r.substr(bi + 4);
    size_t i = 0;
    while (i < body.size()) {
      size_t amp = body.find('&', i);
      if (amp == std::string::npos) amp = body.size();
      const std::string kv = body.substr(i, amp - i);
      const size_t eq = kv.find('=');
      if (eq != std::string::npos) par[kv.substr(0, eq)] = kv.substr(eq + 1);
      i = amp + 1;
    }
  }
  if (path == "/management/v1/configureddevices")
    return alpacaValue("[{\"DeviceName\":\"Pretend mount\",\"DeviceType\":\"Telescope\",\"DeviceNumber\":0,\"UniqueID\":\"sim\"}]");
  const std::string what = path.substr(path.rfind('/') + 1);
  const double t = simUs / 1e6;
  if (method == "GET") {
    if (what == "connected") return alpacaValue("true");
    if (what == "sitelatitude") return alpacaValue(num(W.lat));
    if (what == "sitelongitude") return alpacaValue(num(W.lon));
    if (what == "utcdate") {
      const time_t u = (time_t)(W.epoch0 + t);
      struct tm g;
      gmtime_r(&u, &g);
      char b[48];
      strftime(b, sizeof b, "\"%Y-%m-%dT%H:%M:%S.000Z\"", &g);
      return alpacaValue(b);
    }
    if (what == "equatorialsystem") return alpacaValue("1");
    if (what == "canslewasync") return alpacaValue("true");
    if (what == "canpulseguide") return alpacaValue(tf(W.canPulse));
    if (what == "canmoveaxis") return alpacaValue(tf(W.canMoveAxis));
    if (what == "trackingrates") return alpacaValue(W.noSolarRate ? "[0]" : "[0,1,2,3]");
    if (what == "sideofpier") return alpacaValue(std::to_string(W.pierUnknownAtHome && !W.slewed ? -1 : W.pier));
    if (what == "guideraterightascension" || what == "guideratedeclination") return alpacaValue(num(W.reportRateX * 15.041 / 3600));
    if (what == "atpark") return alpacaValue("false");
    if (what == "slewing") return alpacaValue(tf(W.slewing));
    if (what == "ispulseguiding") return alpacaValue(tf(W.pulseDir >= 0));
    if (what == "rightascension") return alpacaValue(num(W.bRa));
    if (what == "declination") return alpacaValue(num(W.bDec));
    if (what == "tracking") return alpacaValue(tf(W.tracking));
    if (what == "trackingrate") return alpacaValue(std::to_string(W.trackRate));
    return alpacaErr(1024, "not implemented in the pretend mount");
  }
  if (what == "trackingrate") { W.trackRate = atoi(par["TrackingRate"].c_str()); return alpacaOk(); }
  if (what == "connected" || what == "unpark") return alpacaOk();
  if (what == "tracking") { W.tracking = par["Tracking"] == "True"; return alpacaOk(); }
  if (what == "abortslew") { W.slewing = false; return alpacaOk(); }
  if (what == "pulseguide") {
    if (W.slewing) return alpacaErr(1035, "slewing");
    if (W.pulsesRefused || !W.canPulse) return alpacaErr(1035, "ASCOM pulse guiding is off (ST-4 port selected)");
    if (W.pulsesIgnored) return alpacaOk();
    W.pulseDir = atoi(par["Direction"].c_str());
    if (W.pulseDir < 2 && W.pulseDecRevPier == W.pier) W.pulseDir ^= 1;
    W.pulseEnd = t + atof(par["Duration"].c_str()) / 1000.0;
    return alpacaOk();
  }
  if (what == "moveaxis") {
    if (!W.canMoveAxis) return alpacaErr(1024, "can't");
    const int ax = atoi(par["Axis"].c_str());
    const double rate = atof(par["Rate"].c_str());
    if (rate == 0) { if (W.maAxis == ax) W.maAxis = -1; }
    else { W.maAxis = ax; W.maRate = rate; }
    return alpacaOk();
  }
  if (what == "slewtocoordinatesasync") {
    const double ra = atof(par["RightAscension"].c_str()), dec = atof(par["Declination"].c_str());
    if (W.slewsIgnored) return alpacaOk();
    // Drivers check the horizon where they think the target is.
    if (!W.startSlew(ra, dec, t)) return alpacaErr(1035, "below the horizon");
    return alpacaOk();
  }
  return alpacaErr(1024, "not implemented in the pretend mount");
}

// ---------------- Pretend ASIAIR, port 4400 (ASIAIR mode) ----------------
bool simAirUp = false, simStaUp = false;
int simApStations = 1;
static int airReqs = 0;
std::string simAirHandle(const std::string& line) {
  W.requests++;
  airReqs++;
  double id = 0;
  apNumber(line.c_str(), "id", &id);
  char method[48] = "";
  apString(line.c_str(), "method", method, sizeof method);
  const char* pp = apFind(line.c_str(), "params");
  const std::string params = pp ? pp : "";
  const double t = simUs / 1e6;
  std::string result = "0";
  int code = 0;
  const std::string m = method;
  auto strParam = [&]() { const size_t a = params.find('"'), b = params.find('"', a + 1); return a == std::string::npos ? std::string() : params.substr(a + 1, b - a - 1); };
  if (m == "scope_get_location") result = "[" + num(W.lat) + "," + num(W.lon) + "]";
  else if (m == "get_app_state") result = W.airGuiding ? "\"Guiding\"" : "\"Idle\"";
  else if (m == "scope_get_time") {
    const time_t u = (time_t)(W.epoch0 + t);
    struct tm g; gmtime_r(&u, &g);
    char b[40]; strftime(b, sizeof b, "\"%Y-%m-%dT%H:%M:%S\"", &g);
    result = b;
  } else if (m == "scope_goto") {
    double ra = 0, dec = 0;
    sscanf(params.c_str(), "[%lf,%lf", &ra, &dec);
    if (W.altOf(ra, dec, t) < W.airHorizonDeg) {}  // accepted, but it doesn't move (seen 11 Dec 2026, the Sun 10 deg up)
    else if (W.airGotoFault || !W.startSlew(ra, dec, t)) code = 300;
  } else if (m == "scope_is_moving") result = "\"none\"";  // as the AM3N on an ASIAIR Mini answered, even mid-move (6 Dec 2026)
  else if (m == "scope_get_ra_dec") result = "[" + num(W.bRa) + "," + num(W.bDec) + ",0]";
  else if (m == "scope_move") {
    const std::string d = strParam();
    int dir = d == "north" ? 0 : d == "south" ? 1 : d == "east" ? 2 : d == "west" ? 3 : -1;
    if (dir >= 2 && W.airSwapE) dir ^= 1;
    if (dir >= 0 && dir < 2 && W.airSwapN) dir ^= 1;
    if (W.slewing && dir >= 0) code = 207;
    else W.moveDir = dir;
  } else if (m == "scope_abort_slew") { W.slewing = false; W.moveDir = -1; }
  else if (m == "scope_get_slew_rate") result = std::to_string(W.slewIdx);
  else if (m == "scope_set_slew_rate") W.slewIdx = atoi(params.c_str() + 1);
  else if (m == "scope_get_track_mode") result = "{\"list\":[\"Sidereal\",\"Solar\",\"Lunar\"],\"index\":" + std::string(W.trackRate == 2 ? "1" : "0") + "}";
  else if (m == "scope_set_track_mode") { W.trackRate = params.find("Solar") != std::string::npos ? 2 : 0; result = "0"; }
  else if (m == "scope_set_track_state") result = "0";
  else code = 103;
  char head[160];
  snprintf(head, sizeof head, "{\"jsonrpc\":\"2.0\",\"Timestamp\":\"%.3f\",\"method\":\"%s\",\"result\":", t, method);
  std::string reply = std::string(head) + result + ",\"code\":" + std::to_string(code) + ",\"id\":" + std::to_string((long)id) + "}\r\n";
  // PHD2 events arrive mixed in with the replies.
  if (airReqs % 4 == 0) reply = "{\"Event\":\"LoopingExposures\",\"Timestamp\":1,\"Frame\":3,\"id\":0}\r\n" + reply;
  return reply;
}

// ---------------- Pretend main camera, behind the ASIAIR's image port (4800) ----------------
static std::string mainSub;          // the last sub taken: header and payload, as the ASIAIR sends it
static int mainSubsTaken = 0;
static std::vector<uint8_t> mainThumb;  // the thumbnail the ASIAIR saved with the last sub
static int mainThumbW = 0, mainThumbH = 0, mainThumbSeq = 0;
static double mainThumbExpS = 0;  // the exposure the last saved sub was taken at (in its file name)
static double mainScale() { return W.pxArcsec / (W.mainFieldArcmin * 60 / W.mainW); }  // main px per finder px
// Where the Sun's centre is in the main camera's picture, and its radius there (main px).
static void mainSunPos(double fx, double fy, double* x, double* y, double* r) {
  const double s = mainScale(), a = W.mainRot * M_PI / 180;
  const double bx = frameW / 2.0 + W.mainOffE * 60 / W.pxArcsec, by = frameH / 2.0 - W.mainOffN * 60 / W.pxArcsec;
  const double dx = fx - bx, dy = (fy - by) * W.mainFlip;
  *x = W.mainW / 2.0 + s * (dx * cos(a) - dy * sin(a));
  *y = W.mainH / 2.0 + s * (dx * sin(a) + dy * cos(a));
  *r = s * expectedDiamPx() / 2;
}
static bool mainSunVisible() {
  double fx, fy, x, y, r; W.pos(&fx, &fy); mainSunPos(fx, fy, &x, &y, &r);
  const double nx = std::max(0.0, std::min((double)W.mainW, x)), ny = std::max(0.0, std::min((double)W.mainH, y));
  return hypot(x - nx, y - ny) < r - 2;
}
static void put16(std::string& b, size_t at, int v) { b[at] = (char)(v >> 8); b[at + 1] = (char)v; }
static std::string mainHeader(int id, uint32_t len, int w, int h) {
  std::string b(80, '\0');
  put16(b, 0, 963); put16(b, 2, 2); put16(b, 4, 80);  // as a real ASIAIR (9 Dec 2026): version 2, little-endian pixels
  b[6] = (char)(len >> 24); b[7] = (char)(len >> 16); b[8] = (char)(len >> 8); b[9] = (char)len;
  b[12] = 0; b[13] = 1; b[14] = 3; b[15] = (char)id;
  put16(b, 16, w); put16(b, 18, h);
  return b;
}
static void takeMainSub() {
  double fx, fy, x, y, r; W.pos(&fx, &fy); mainSunPos(fx, fy, &x, &y, &r);
  if (W.mainExpS < W.mainExpLo || W.mainExpS > W.mainExpHi) x = y = -1e6;  // wrong exposure for the filter: nothing shows
  const bool crop = W.mainCropW && mainSubsTaken >= 1;
  const int w = crop ? W.mainCropW : W.mainW, h = crop ? W.mainCropH : W.mainH;
  if (crop) { x -= W.mainCropX; y -= W.mainCropY; }
  std::string px((size_t)w * h * 2, '\0');
  std::uniform_int_distribution<int> noise(-40, 40);
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      const double d = hypot(i - x, j - y);
      double v = 800;
      if (d < r + 2) v = d < r - 2 ? 30000 - 8000 * (d / r) * (d / r) : 800 + 22000 * (r + 2 - d) / 4;  // limb darkening, soft edge
      const int q = std::max(0, std::min(65535, (int)v + noise(W.rng)));
      px[((size_t)j * w + i) * 2] = (char)q; px[((size_t)j * w + i) * 2 + 1] = (char)(q >> 8);  // little-endian
    }
  if (W.mainZip) {
    // A ZIP holding one deflated member, then a token central directory (the finder stops reading at the picture's end).
    z_stream z = z_stream();
    deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
    std::string def(deflateBound(&z, px.size()), '\0');
    z.next_in = (Bytef*)px.data(); z.avail_in = px.size(); z.next_out = (Bytef*)&def[0]; z.avail_out = def.size();
    deflate(&z, Z_FINISH); def.resize(z.total_out); deflateEnd(&z);
    // As a real ASIAIR: ZIP64, sizes 0xFFFFFFFF here and in a data descriptor after the data, a 29-byte extra field.
    std::string lh(30, '\0');
    auto le16 = [](std::string& b, size_t at, int v) { b[at] = (char)v; b[at + 1] = (char)(v >> 8); };
    auto le32 = [&](std::string& b, size_t at, uint32_t v) { le16(b, at, v & 0xffff); le16(b, at + 2, v >> 16); };
    le32(lh, 0, 0x04034b50); le16(lh, 4, 45); le16(lh, 6, 8); le16(lh, 8, 8);
    le32(lh, 18, 0xFFFFFFFFu); le32(lh, 22, 0xFFFFFFFFu); le16(lh, 26, 8); le16(lh, 28, 29);
    const std::string zipped = lh + "raw_data" + std::string(29, '\0') + def + std::string("PK\x07\x08") + std::string(20, '\0') +
                               std::string("PK\x01\x02") + std::string(42, '\0');
    mainSub = mainHeader(0, (uint32_t)zipped.size(), w, h) + zipped;
  } else
    mainSub = mainHeader(0, (uint32_t)px.size(), w, h) + px;
  mainSubsTaken++;
  // The ASIAIR saves it, with a thumbnail beside it: 244 px wide, already stretched (sky dark, the Sun white).
  {
    const double ts = 244.0 / w;
    mainThumbW = 244; mainThumbH = (int)lround(h * ts);
    mainThumb.assign((size_t)mainThumbW * mainThumbH, 0);
    std::uniform_int_distribution<int> tn(-6, 6);
    const double tx = x * ts, ty = y * ts, tr = r * ts;
    for (int j = 0; j < mainThumbH; j++)
      for (int i = 0; i < mainThumbW; i++) {
        const double d = hypot(i + 0.5 - tx, j + 0.5 - ty);
        double v = 40;
        if (d < tr + 1) v = d < tr - 1 ? 255 - 25 * (d / tr) * (d / tr) : 40 + 200 * (tr + 1 - d) / 2;
        mainThumb[(size_t)j * mainThumbW + i] = (uint8_t)std::max(0, std::min(255, (int)v + tn(W.rng)));
      }
    mainThumbSeq++;
    mainThumbExpS = W.mainExpS;
  }
  if (simEcho) printf("[sim %7.1f s] main camera sub %d: Sun at %.0f, %.0f r %.0f\n", simUs / 1e6, mainSubsTaken, x, y, r);
}
// The ASIAIR's share, as Thumbs.ino reads it (SFT_SIM): the newest saved sub's thumbnail.
bool simThumbNewest(uint64_t* mtime, char* name, size_t n) {
  if (!simAirUp) return false;
  *mtime = mainThumbSeq;
  if (mainThumbSeq) snprintf(name, n, "Preview\\Sun\\Preview_Sun_%.1fms_Bin1_%d_thn.jpg", mainThumbExpS * 1000, mainThumbSeq); else name[0] = 0;
  simAdvance(300000);  // a listing takes a few tenths of a second
  return true;
}
bool simThumbRead(uint8_t* gray, int* w, int* h) {
  if (mainThumb.empty()) return false;
  memcpy(gray, mainThumb.data(), mainThumb.size()); *w = mainThumbW; *h = mainThumbH;
  simAdvance(200000);
  return true;
}
std::string simMainGreeting() { const std::string t = "server connected!"; return mainHeader(1, t.size(), 0, 0) + t; }
std::string simMainHandle(const std::string& line) {
  char method[48] = "";
  apString(line.c_str(), "method", method, sizeof method);
  if (!strcmp(method, "test_connection")) return mainHeader(1, 0, 0, 0);
  if (!strcmp(method, "get_current_img")) {
    if (mainSub.empty()) { const std::string t = "there is no image now"; return mainHeader(0, t.size(), 0, 0) + t; }
    return mainSub;
  }
  return mainHeader(0, 0, 0, 0);
}
// The ASIAIR's command port (4700), as tried on a 2600MC Air (10 Dec 2026): any signature is accepted; on the
// Preview page, nothing running but the last Preview's annotation; save_image takes the sub (as Preview + Save).
static int mainUserSubs = 0, mainFinderSubs = 0;
static bool mainExpChanged = false;  // the user's long exposure was set (after the finder's first Preview)
std::string simShootHandle(const std::string& line) {
  char method[48] = "";
  apString(line.c_str(), "method", method, sizeof method);
  double id = 0;
  apNumber(line.c_str(), "id", &id);
  char hb[120];
  snprintf(hb, sizeof hb, "{\"jsonrpc\":\"2.0\",\"Timestamp\":\"1.0\",\"method\":\"%s\",", method);
  const std::string h = hb, tail = ",\"code\":0,\"id\":" + std::to_string((int)id) + "}\n";
  char b[400];
  if (!strcmp(method, "get_verify_str")) return h + "\"result\":\"0123456789abcdef0123456789abcdef\"" + tail;
  if (!strcmp(method, "get_app_state"))
    return h + "\"result\":{\"page\":\"preview\",\"annotate\":{\"is_working\":true,\"lapse_ms\":5},\"solve\":{\"is_working\":false,\"lapse_ms\":5},"
               "\"capture\":{\"exposure_mode\":\"single\",\"is_working\":false,\"state\":\"idle\"},\"auto_focus\":{\"result\":{},\"is_working\":false}}" + tail;
  if (!strcmp(method, "get_camera_exp_and_bin")) { snprintf(b, sizeof b, "\"result\":{\"exposure\":%.0f,\"bin\":1}", W.mainExpS * 1e6); return h + b + tail; }
  if (!strcmp(method, "start_exposure")) {
    snprintf(b, sizeof b, "{\"Event\":\"Exposure\",\"page\":\"preview\",\"state\":\"start\",\"exp_us\":%.0f,\"gain\":100}\n"
             "{\"Event\":\"Exposure\",\"page\":\"preview\",\"state\":\"downloading\"}\n{\"Event\":\"Exposure\",\"page\":\"preview\",\"state\":\"complete\"}\n", W.mainExpS * 1e6);
    return h + "\"result\":0" + tail + b;
  }
  if (!strcmp(method, "set_control_value")) {
    const char* v = apFind(line.c_str(), "params");
    const char* c = v ? strchr(v, ',') : nullptr;
    if (c) W.mainExpS = atof(c + 1) / 1e6;
    return h + "\"result\":0" + tail;
  }
  if (!strcmp(method, "save_image")) {
    takeMainSub(); mainFinderSubs++;
    if (W.mainExpLater > 0 && mainFinderSubs == 1) { mainExpChanged = true; }
    return h + "\"result\":0" + tail + "{\"Event\":\"SaveImage\",\"state\":\"start\"}\n{\"Event\":\"SaveImage\",\"state\":\"complete\",\"filename\":\"Preview_Sun.fit\"}\n";
  }
  return h + "\"result\":0" + tail;
}

// The pretend user (and the ASIAIR's own loop): subs, and answers on the page.
static double mainLastTake = -1, mainAskSeen = -1, mainOfferSeen = -1;
static bool mainTook = false;
static void simMainTick() {
  if (!W.mainMode) return;
  const double t = simUs / 1e6;
  // Offered to centre it: the user presses Centre it after a few seconds.
  if (mc.st == McSt::DONE && mc.offer) {
    if (mainOfferSeen < 0) mainOfferSeen = t;
    if (t - mainOfferSeen >= 4) { mainOfferSeen = -1; mcCentre(); }
    return;
  }
  mainOfferSeen = -1;
  if (W.mainMode == 1) {  // only while the check runs, to keep the sim quick
    const bool on = mc.st == McSt::HOLD || mc.st == McSt::SUB || (mc.st == McSt::DONE && mc.bg);
    if (on && (mainLastTake < 0 || t - mainLastTake >= W.mainEvery)) { takeMainSub(); mainLastTake = t; }
    if (!W.mainAnswers) return;
  }
  if (W.mainMode == 4 && mc.hand && mc.st == McSt::FRAME) {
    // A person at the eyepiece: try an arrow; if the Sun moved away from the middle, undo it and try the next.
    static double lastPress = -1, before = 0; static int dir = 0, presses = 0; static bool trying = false;
    if (t - lastPress < 3) return;
    lastPress = t;
    double x, y, r; mainSunPos(mcTargetX(), mcTargetY(), &x, &y, &r);
    const double off = hypot(x - W.mainW / 2.0, y - W.mainH / 2.0), shortSide = std::min(W.mainW, W.mainH);
    const float step = off > 0.25 * shortSide ? 3 : 1;
    if (trying) {
      trying = false;
      if (off >= before) { mcFrame(dir ^ 1, step); dir = (dir + 1) % 4; return; }  // wrong way: back, next arrow
    }
    if (off < 0.06 * shortSide || ++presses > 60) { mcFrameSave(); return; }
    before = off; trying = true;
    mcFrame(dir, step);
    return;
  }
  if (mainExpChanged && mc.st == McSt::HOLD) { mainExpChanged = false; W.mainExpS = W.mainExpLater; }  // the user leaves a long one set
  if (mc.st != McSt::SUB) { mainAskSeen = -1; mainTook = false; return; }
  if (mainAskSeen < 0) mainAskSeen = t;
  if (t - mainAskSeen < 6) return;  // the user takes a few seconds
  if (W.mainMode == 2 && mc.autoSrc && !mc.cont && !mainTook && !mc.shoot) {
    // With the key the finder takes them; the user only does when the page asks (exposure too long: shortened first).
    if (!W.mainKey || strstr(mc.msg, "take a Preview") || strstr(mc.msg, "Take a Preview")) {
      if (strstr(mc.msg, "too long")) W.mainExpS = 0.01;
      if (strstr(mc.msg, "starting exposure")) W.mainExpS = 0.0002;  // the user sets one that shows the Sun with their filter
      takeMainSub(); mainUserSubs++; mainTook = true;
    }
  }
  const bool answers = W.mainMode == 3 || W.mainMode == 4 || W.mainAnswers;
  if (answers && mc.asked && t - mainAskSeen >= (W.mainAnswerFirst ? 6 : 8)) { mainAskSeen = -1; mainTook = false; mcAnswer(mainSunVisible()); }
}

// ---------------- Pretend INDI server, port 7624 (INDI mode) ----------------
// Behaves like INDI's own telescope simulator (indi_simulator_telescope, checked 6 Dec 2026 with
// tools/indi_check.cpp): the mount's properties only appear once its driver is connected; a slew sets the
// coordinates Busy, then Ok; INDI's "east" pulse goes the other way to ASCOM's, and on one side of the pier
// so does "north". The coordinates are pushed every second, as the real server does.
bool simIndiUp = false;
static std::string indiIn;
static double indiLastPush = -1;
static int indiLastPier = -9, indiLastTrack = -9, indiLastSlewing = -1;
static bool indiConnected = false;
static int indiSlewIdx = 2;  // "3x", as INDI's simulator starts
static const char* indiRates[] = {"1x", "2x", "3x", "4x"};
static const double indiRateX[] = {1, 8, 64, 600};
static const char* const INDI_DEV = "Pretend INDI Mount";

static std::string indiTs() {
  const time_t u = (time_t)(W.epoch0 + simUs / 1e6);
  struct tm g; gmtime_r(&u, &g);
  char b[40]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", &g);
  return b;
}
static std::string indiVec(const char* kind, bool def, const char* name, const char* state, const std::string& elems) {
  return std::string("<") + (def ? "def" : "set") + kind + "Vector device=\"" + INDI_DEV + "\" name=\"" + name + "\" state=\"" + state +
         "\" timestamp=\"" + indiTs() + "\">\n" + elems + "</" + (def ? "def" : "set") + kind + "Vector>\n";
}
static std::string indiEl(const char* kind, bool def, const char* name, const std::string& v) {
  return std::string("  <") + (def ? "def" : "one") + kind + " name=\"" + name + "\">\n" + v + "\n  </" + (def ? "def" : "one") + kind + ">\n";
}
static std::string onOff(bool b) { return b ? "On" : "Off"; }
static std::string indiCoords(bool def) {
  return indiVec("Number", def, "EQUATORIAL_EOD_COORD", W.slewing ? "Busy" : "Ok",
                 indiEl("Number", def, "RA", num(W.bRa)) + indiEl("Number", def, "DEC", num(W.bDec)));
}
static std::string indiPier(bool def) {
  const int p = W.pierUnknownAtHome && !W.slewed ? -1 : W.pier;
  return indiVec("Switch", def, "TELESCOPE_PIER_SIDE", "Ok", indiEl("Switch", def, "PIER_WEST", onOff(p == 1)) + indiEl("Switch", def, "PIER_EAST", onOff(p == 0)));
}
static std::string indiTrack(bool def) {
  return indiVec("Switch", def, "TELESCOPE_TRACK_STATE", "Ok", indiEl("Switch", def, "TRACK_ON", onOff(W.tracking)) + indiEl("Switch", def, "TRACK_OFF", onOff(!W.tracking)));
}
static std::string indiSlewRate(bool def) {
  std::string e;
  for (int i = 0; i < 4; i++) e += indiEl("Switch", def, indiRates[i], onOff(i == indiSlewIdx));
  return indiVec("Switch", def, "TELESCOPE_SLEW_RATE", "Ok", e);
}
static std::string indiConnection(bool def) {
  return indiVec("Switch", def, "CONNECTION", indiConnected ? "Ok" : "Idle",
                 indiEl("Switch", def, "CONNECT", onOff(indiConnected)) + indiEl("Switch", def, "DISCONNECT", onOff(!indiConnected)));
}
// What a connected driver defines.
static std::string indiMountDefs() {
  std::string o;
  o += indiVec("Switch", true, "ON_COORD_SET", "Idle", indiEl("Switch", true, "TRACK", "On") + indiEl("Switch", true, "SLEW", "Off") + indiEl("Switch", true, "SYNC", "Off"));
  o += indiCoords(true);
  o += indiVec("Switch", true, "TELESCOPE_ABORT_MOTION", "Idle", indiEl("Switch", true, "ABORT", "Off"));
  std::string modes = indiEl("Switch", true, "TRACK_SIDEREAL", "On");
  if (!W.noSolarRate) modes += indiEl("Switch", true, "TRACK_SOLAR", "Off");
  o += indiVec("Switch", true, "TELESCOPE_TRACK_MODE", "Idle", modes);
  o += indiTrack(true);
  if (W.canMoveAxis) {
    o += indiVec("Switch", true, "TELESCOPE_MOTION_NS", "Idle", indiEl("Switch", true, "MOTION_NORTH", "Off") + indiEl("Switch", true, "MOTION_SOUTH", "Off"));
    o += indiVec("Switch", true, "TELESCOPE_MOTION_WE", "Idle", indiEl("Switch", true, "MOTION_WEST", "Off") + indiEl("Switch", true, "MOTION_EAST", "Off"));
    o += indiSlewRate(true);
  }
  o += indiVec("Text", true, "TIME_UTC", "Idle", "  <defText name=\"UTC\" label=\"UTC Time\"/>\n  <defText name=\"OFFSET\" label=\"UTC Offset\"/>\n");
  o += indiVec("Number", true, "GEOGRAPHIC_COORD", "Ok",
               indiEl("Number", true, "LAT", num(W.lat)) + indiEl("Number", true, "LONG", num(W.lon < 0 ? W.lon + 360 : W.lon)) + indiEl("Number", true, "ELEV", "0"));
  o += indiVec("Switch", true, "TELESCOPE_PARK", "Ok", indiEl("Switch", true, "PARK", "Off") + indiEl("Switch", true, "UNPARK", "On"));
  o += indiPier(true);
  if (W.canPulse) {
    o += indiVec("Number", true, "TELESCOPE_TIMED_GUIDE_NS", "Idle", indiEl("Number", true, "TIMED_GUIDE_N", "0") + indiEl("Number", true, "TIMED_GUIDE_S", "0"));
    o += indiVec("Number", true, "TELESCOPE_TIMED_GUIDE_WE", "Idle", indiEl("Number", true, "TIMED_GUIDE_W", "0") + indiEl("Number", true, "TIMED_GUIDE_E", "0"));
    o += indiVec("Number", true, "GUIDE_RATE", "Idle", indiEl("Number", true, "GUIDE_RATE_WE", num(W.reportRateX)) + indiEl("Number", true, "GUIDE_RATE_NS", num(W.reportRateX)));
  }
  indiLastPier = W.pier; indiLastTrack = W.tracking; indiLastSlewing = W.slewing;
  return o;
}
static std::string attrOf(const std::string& m, const char* a) {
  const std::string k = std::string(a) + "=\"";
  size_t i = m.find(" " + k);
  if (i == std::string::npos) return "";
  i += k.size() + 1;
  return m.substr(i, m.find('"', i) - i);
}
// The value of element el in a new…Vector message ("" if it isn't there).
static std::string elOf(const std::string& m, const char* el) {
  const size_t i = m.find("name=\"" + std::string(el) + "\"");
  if (i == std::string::npos) return "";
  const size_t a = m.find('>', i) + 1, b = m.find('<', a);
  std::string v = m.substr(a, b - a);
  while (!v.empty() && isspace((unsigned char)v.back())) v.pop_back();
  while (!v.empty() && isspace((unsigned char)v.front())) v.erase(0, 1);
  return v;
}
static std::string indiMessage(const std::string& m) {
  const double t = simUs / 1e6;
  if (m.find("<getProperties") == 0) {
    std::string o = indiVec("Switch", true, "CONNECTION", "Idle", indiEl("Switch", true, "CONNECT", onOff(indiConnected)) + indiEl("Switch", true, "DISCONNECT", onOff(!indiConnected)));
    o += indiVec("Text", true, "DRIVER_INFO", "Idle", indiEl("Text", true, "DRIVER_NAME", "Pretend") + indiEl("Text", true, "DRIVER_INTERFACE", "5"));
    // A camera too, as on a real rig: the finder must pick the mount.
    o.insert(0, "<defTextVector device=\"CCD Simulator\" name=\"DRIVER_INFO\" state=\"Idle\" timestamp=\"" + indiTs() +
                    "\">\n  <defText name=\"DRIVER_INTERFACE\">\n2\n  </defText>\n</defTextVector>\n");
    if (indiConnected) o += indiMountDefs();
    return o;
  }
  const std::string name = attrOf(m, "name");
  if (name == "CONNECTION") {
    if (elOf(m, "CONNECT") == "On" && !indiConnected) { indiConnected = true; return indiConnection(false) + indiMountDefs(); }
    return indiConnection(false);
  }
  if (!indiConnected) return "";
  if (name == "TELESCOPE_TRACK_STATE") { W.tracking = elOf(m, "TRACK_ON") == "On"; indiLastTrack = W.tracking; return indiTrack(false); }
  if (name == "TELESCOPE_TRACK_MODE" || name == "ON_COORD_SET" || name == "TELESCOPE_PARK") return "";
  if (name == "TELESCOPE_SLEW_RATE") {
    for (int i = 0; i < 4; i++) if (elOf(m, indiRates[i]) == "On") indiSlewIdx = i;
    return indiSlewRate(false);
  }
  if (name == "EQUATORIAL_EOD_COORD") {
    const double ra = atof(elOf(m, "RA").c_str()), dec = atof(elOf(m, "DEC").c_str());
    if (W.slewsIgnored) return indiVec("Number", false, "EQUATORIAL_EOD_COORD", "Ok", indiEl("Number", false, "RA", num(W.bRa)) + indiEl("Number", false, "DEC", num(W.bDec)));
    if (!W.startSlew(ra, dec, t)) return indiVec("Number", false, "EQUATORIAL_EOD_COORD", "Alert", indiEl("Number", false, "RA", num(W.bRa)) + indiEl("Number", false, "DEC", num(W.bDec)));
    indiLastSlewing = 1;
    return indiCoords(false);
  }
  if (name == "TELESCOPE_ABORT_MOTION") { W.slewing = false; W.maAxis = -1; return indiCoords(false); }
  if (name == "TELESCOPE_TIMED_GUIDE_NS" || name == "TELESCOPE_TIMED_GUIDE_WE") {
    const bool ns = name == "TELESCOPE_TIMED_GUIDE_NS";
    const double a = atof(elOf(m, ns ? "TIMED_GUIDE_N" : "TIMED_GUIDE_W").c_str()), b = atof(elOf(m, ns ? "TIMED_GUIDE_S" : "TIMED_GUIDE_E").c_str());
    if (W.slewing || W.pulsesRefused) return indiVec("Number", false, name.c_str(), "Alert", "");
    if (W.pulsesIgnored) return indiVec("Number", false, name.c_str(), "Ok", "");
    // Alpaca's directions in the pretend mount: 0 N, 1 S, 2 E, 3 W. INDI's east goes the other way to Alpaca's.
    int dir = ns ? (a > 0 ? 0 : 1) : (b > 0 ? 3 : 2);
    if (dir < 2 && W.pulseDecRevPier == W.pier) dir ^= 1;
    W.pulseDir = dir;
    W.pulseEnd = t + std::max(a, b) / 1000.0;
    return indiVec("Number", false, name.c_str(), "Busy", "");
  }
  if (name == "TELESCOPE_MOTION_WE" || name == "TELESCOPE_MOTION_NS") {
    const bool we = name == "TELESCOPE_MOTION_WE";
    const bool plus = elOf(m, we ? "MOTION_WEST" : "MOTION_NORTH") == "On", minus = elOf(m, we ? "MOTION_EAST" : "MOTION_SOUTH") == "On";
    const int ax = we ? 0 : 1;
    if (!plus && !minus) { if (W.maAxis == ax) W.maAxis = -1; }
    else { W.maAxis = ax; W.maRate = (plus ? 1 : -1) * indiRateX[indiSlewIdx] * 15.041 / 3600; }
    return indiVec("Switch", false, name.c_str(), plus || minus ? "Busy" : "Ok", "");
  }
  return "";
}
std::string simIndiHandle(const std::string& in) {
  W.requests++;
  indiIn += in;
  std::string out;
  while (true) {
    const size_t a = indiIn.find('<');
    if (a == std::string::npos) { indiIn.clear(); break; }
    size_t end;
    if (indiIn.compare(a, 14, "<getProperties") == 0) {
      end = indiIn.find("/>", a);
      if (end == std::string::npos) break;
      end += 2;
    } else {
      const size_t sp = indiIn.find_first_of(" >", a);
      if (sp == std::string::npos) break;
      const std::string tag = indiIn.substr(a + 1, sp - a - 1);
      end = indiIn.find("</" + tag + ">", a);
      if (end == std::string::npos) break;
      end += tag.size() + 3;
    }
    out += indiMessage(indiIn.substr(a, end - a));
    indiIn.erase(0, end);
  }
  return out;
}
std::string simIndiPoll() {
  if (!indiConnected) return "";
  const double t = simUs / 1e6;
  std::string o;
  if (t - indiLastPush >= 1.0 || (int)W.slewing != indiLastSlewing) { o += indiCoords(false); indiLastPush = t; indiLastSlewing = W.slewing; }
  if (W.pier != indiLastPier) { o += indiPier(false); indiLastPier = W.pier; }
  if ((int)W.tracking != indiLastTrack) { o += indiTrack(false); indiLastTrack = W.tracking; }
  return o;
}

void simAdvance(uint64_t us) {
  // 1 ms steps, so pulses end on time and the mount moves smoothly.
  while (us) {
    const uint64_t d = us < 1000 ? us : 1000;
    simUs += d;
    us -= d;
    W.step(d / 1e6);
  }
}

// ---------------- Pretend camera ----------------
static uint8_t frameBuf[1280 * 1024];
static camera_fb_t simFb;
static sensor_t simSensor;
static int sensorSet(sensor_t*, int) { return 0; }
esp_err_t esp_camera_init(const camera_config_t*) { return ESP_OK; }
esp_err_t esp_camera_deinit() { return ESP_OK; }
sensor_t* esp_camera_sensor_get() {
  simSensor.id.PID = OV2640_PID;
  simSensor.set_exposure_ctrl = simSensor.set_aec2 = simSensor.set_gain_ctrl = simSensor.set_agc_gain = simSensor.set_aec_value = sensorSet;
  return &simSensor;
}
void esp_camera_fb_return(camera_fb_t*) {}
camera_fb_t* esp_camera_fb_get() {
  // A frame takes ~70 ms to come out of the sensor; it shows the Sun as it was when exposed.
  double sx, sy;
  W.pos(&sx, &sy);
  std::normal_distribution<double> seeing(0, W.seeingPx);
  sx += seeing(W.rng); sy += seeing(W.rng);
  const int w = frameW, h = frameH;
  const double r = expectedDiamPx() / 2;
  std::uniform_int_distribution<int> noise(-3, 3);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      double v = 12;
      if (W.inView && !W.cloud) {
        const double dx = x - sx, dy = y - sy, d = sqrt(dx * dx + dy * dy);
        if (d < r + 1) v = d < r - 1 ? 222 : 12 + 210 * (r + 1 - d) / 2;  // soft 2 px limb
      }
      frameBuf[y * w + x] = (uint8_t)constrain((int)v + noise(W.rng), 0, 255);
    }
  }
  simAdvance(70000);
  simFb.buf = frameBuf; simFb.len = w * h; simFb.width = w; simFb.height = h; simFb.format = PIXFORMAT_GRAYSCALE;
  simFb.timestamp.tv_sec = simUs / 1000000; simFb.timestamp.tv_usec = simUs % 1000000;
  return &simFb;
}

// ---------------- Scenarios ----------------
struct Event { double t; int kind; double a, b; };  // kind: 0 GoTo into view at (a,b) px off target, 1 bump by (a,b) px, 2 meridian flip,
                                                    // 3 the driver stops tracking (a limit), 4 the ASIAIR app sets the
                                                    // site (a, b), 5 the user presses Stop, 6 phones on SolarFinder (a),
                                                    // 7 the second network lost, 8 back, 9 the page's Turn it off now,
                                                    // 10 the page's Keep it on, 11 the user presses Find the Sun,
                                                    // 12 the cloud passes
struct Scenario {
  const char* name;
  const char* what;
  void (*setupWorld)(World&);
  double runS;
  std::vector<Event> events;
  bool raOnly = false;
  // Expectations
  bool expectCal = true;           // calibration should succeed
  double expectBacklashS = -1;     // DEC backlash measured near this (s), -1 = don't check
  double maxHoldArcmin = 1.0;      // RMS error while holding, last half of the run
  const char* expectLog = nullptr; // a log line that must appear
  bool pc = false;                 // PC mode: the finder finds the Sun itself through Alpaca
  bool air = false;                // ...through the ASIAIR instead (needs pc too)
  bool stopsHolding = false;       // the finder is meant to stop while holding: no holding error to check
  bool indi = false;               // ...through an INDI server instead (needs pc too)
  int expectMain = 0;              // the main camera check: 0 not run (target already set); 1 the Sun ends up in
                                   // the main camera's picture; 2 centred in it; -1 runs, but no target may be saved
  int maxSubs = 99;                // main mode 2: most subs the user may be asked for
  bool autoStart = false;          // Start by itself on, nobody presses Find: it must start exactly once
  int expectAp = -1;               // the finder's own WiFi at the end: -1 don't check, 0 off, 1 on
  const char* expectNoLog = nullptr; // a log line that must not appear
};

static std::vector<std::string> logSeen;
static double firstCentredS = -1;
static bool simRaOnly = false;  // when it first reported "Centred"
static double nowS() { return simUs / 1e6; }

static uint32_t seenLog = 0;
static void runLoop(double untilS, std::vector<Event>& ev, size_t& next, std::vector<double>* errs, double holdFromS) {
  while (nowS() < untilS) {
    while (next < ev.size() && nowS() >= ev[next].t) {
      Event& e = ev[next++];
      if (e.kind == 0) { W.inView = true; W.baseX = targetX() + e.a; W.baseY = targetY() + e.b; W.ra = W.decGear = W.decOut = 0; W.decGear = 0; }
      if (e.kind == 1 && W.pc) { W.alignE += e.a * W.pxArcsec / 3600; W.alignN -= e.b * W.pxArcsec / 3600; }
      else if (e.kind == 1) { W.baseX += e.a; W.baseY += e.b; }
      if (e.kind == 2 && W.pc) {
        // Meridian flip: the mount changes side, and the picture turns 180 degrees.
        W.pier ^= 1; W.rotDeg += 180;
        W.alignE += e.a * W.pxArcsec / 3600; W.alignN += e.b * W.pxArcsec / 3600;
      } else if (e.kind == 2) {
        // Meridian flip: the GoTo puts the Sun back near where it was, but the picture is now turned 180 degrees.
        double x, y; W.pos(&x, &y);
        W.rotDeg += 180; W.ra = W.decGear = W.decOut = 0; W.driftRa = W.driftDec = W.peArcsec = 0;
        W.baseX = x + e.a; W.baseY = y + e.b;
      }
      if (e.kind == 3) { W.tracking = false; W.driftRa += 15.04; }
      if (e.kind == 4) { W.lat = e.a; W.lon = e.b; }        // the ASIAIR app connects and sets the site
      if (e.kind == 5) stopFinder("Stopped from the page."); // the user presses Stop
      if (e.kind == 6) simApStations = (int)e.a;
      if (e.kind == 7) simStaUp = false;
      if (e.kind == 8) simStaUp = true;
      if (e.kind == 9) apOffSoon();
      if (e.kind == 10) apKeepOn();
      if (e.kind == 11) startFinder();                       // the user presses Find the Sun
      if (e.kind == 12) W.cloud = false;                     // the cloud passes
      if (simEcho) printf("[sim %7.1f s] event %d\n", nowS(), e.kind);
    }
    loop();
    simMainTick();
    simAdvance(2000);
    while (seenLog < logSeq) logSeen.push_back(logBuf[seenLog++ % LOG_LINES].c_str());
    if (firstCentredS < 0 && mode == Mode::CENTRING && centredCount >= 2) firstCentredS = nowS();
    // Holding error: once centred, over the last part of the run (after any event has settled).
    if (errs && firstCentredS >= 0 && nowS() >= holdFromS && mode == Mode::CENTRING) {
      static double lastS = 0;
      if (nowS() - lastS >= 1.0) {
        lastS = nowS();
        double x, y; W.pos(&x, &y);
        const double ex = x - targetX(), ey = y - targetY();
        double e = sqrt(ex * ex + ey * ey);
        if (simRaOnly) { const double a = W.rotDeg * M_PI / 180; e = fabs(ex * cos(a) + ey * sin(a)); }  // along RA only
        errs->push_back(e * W.pxArcsec / 60);
      }
    }
  }
}

static bool logHas(const char* s) {
  for (auto& l : logSeen) if (l.find(s) != std::string::npos) return true;
  return false;
}

static int runScenario(const Scenario& sc, bool verbose) {
  simEcho = verbose;
  if (verbose) printf("=== %s: %s\n", sc.name, sc.what);
  for (int& p : simPinLevel) p = 1;  // inputs pulled up
  setup();
  W = World();
  W.pxArcsec = arcsecPerPx();
  sc.setupWorld(W);
  W.inView = false;
  cfg.targetX = 158.0f; cfg.targetY = 121.0f;  // target already set (first-time setup done)
  if (sc.expectMain) cfg.targetX = cfg.targetY = -1;  // first-time setup: the main camera check sets it
  saveSettings();
  if (sc.raOnly) setRaOnly(true);
  setVisual(W.mainMode == 4);
  shootForget();
  setAirKey(W.mainKey ? "-----BEGIN PRIVATE KEY-----\nsim\n-----END PRIVATE KEY-----\n" : "");
  mainUserSubs = mainFinderSubs = 0;
  if (sc.pc) {
    W.pc = true;
    W.inView = true;  // the geometry decides whether the Sun is in the frame
    if (W.epoch0 == 0) W.epoch0 = sunDaysFromCivil(2026, 12, 6) * 86400.0 + 11.5 * 3600;  // 6 Dec, 11:30 UTC
    simAlpacaUp = !sc.air && !sc.indi;
    simAirUp = simStaUp = sc.air;  // ASIAIR mode: the finder has joined the ASIAIR's hotspot
    simIndiUp = sc.indi && !W.serverDown;
    if (sc.indi) simStaUp = true;  // INDI mode: the finder has joined the rig's network
    if (sc.air) W.reportRateX = W.airRateX;  // for the rate check: calibration measures the move speed
    pc.drive = (uint8_t)(sc.air ? Drive::ASIAIR : sc.indi ? Drive::INDI : Drive::ALPACA);
    pc.host[0] = 0;
    if (sc.indi) strcpy(pc.host, "192.168.1.20");
    pc.port = 11111;
    pc.dev = -1;
    if (sc.expectAp >= 0) strcpy(pc.ssid, "ASIAIR_sim");  // the second network joined (the SolarFinder WiFi tests)
    pcSave();
  }
  if (W.followAgoS >= 0) followSave((uint32_t)(W.epoch0 - W.followAgoS));  // as if from before a power cut
  simRaOnly = sc.raOnly;
  // Press Start, then the GoTo brings the Sun into view (in PC mode, the finder slews there itself).
  seenLog = logSeq;
  if (sc.autoStart) setAutoStart(true);  // nobody presses Find
  else startFinder();
  std::vector<Event> ev = sc.events;
  std::sort(ev.begin(), ev.end(), [](const Event& a, const Event& b) { return a.t < b.t; });
  size_t next = 0;
  std::vector<double> errs;
  const double lastEvent = ev.empty() ? 0 : ev.back().t;
  runLoop(sc.runS, ev, next, &errs, std::max(sc.runS * 0.6, lastEvent + 0.6 * (sc.runS - lastEvent)));

  if (getenv("SIM_DEBUGCR")) { LegFit f = calFitLeg(); printf("cr.n=%d cum=%u dead=%.2f v=%.4f,%.4f\n", cr.n, cr.cumMs, f.t0, f.vx, f.vy); for (int i = 0; i < cr.n; i++) printf("  %.1f %.2f %.2f\n", cr.t[i], cr.x[i], cr.y[i]); }
  // Results
  const float k = arcsecPerPx() / SIDEREAL_ARCSEC_PER_S;
  const bool calOk = cal.valid;
  const double raRate = sqrt(cal.raX * cal.raX + cal.raY * cal.raY) * k;
  const double decRate = sqrt(cal.decX * cal.decX + cal.decY * cal.decY) * k;
  double rms = 0, mx = 0;
  for (double e : errs) { rms += e * e; mx = std::max(mx, e); }
  rms = errs.empty() ? -1 : sqrt(rms / errs.size());
  std::vector<std::string> fails;
  char b[200];
  if (calOk != sc.expectCal) { snprintf(b, sizeof b, "calibration %s", calOk ? "succeeded (expected to fail)" : "failed"); fails.push_back(b); }
  if (sc.expectCal && calOk && !W.pulsesIgnored && !W.pulsesRefused && W.canPulse) {  // MoveAxis speeds are measured: holding is the test there
    const double tol = 0.12 + (fabs(W.driftRa) + fabs(W.driftDec) + W.peArcsec * 2 * M_PI / W.pePeriodS) / (15.04 * W.decX);
    double wantRa = W.raPlusX, wantDec = W.decX;
    if (sc.pc) {  // PC mode takes the rates from the driver; RA on the sky shrinks with cos(Dec)
      double ra, dec; W.actual(&ra, &dec);
      wantRa = W.reportRateX * World::cosd(dec); wantDec = sc.air && W.airDecRateX > 0 ? W.airDecRateX : W.reportRateX;
    }
    if (fabs(raRate - wantRa) > tol * wantRa) { snprintf(b, sizeof b, "RA rate %.2fx, expected %.2fx", raRate, wantRa); fails.push_back(b); }
    if (!sc.raOnly && fabs(decRate - wantDec) > tol * wantDec) { snprintf(b, sizeof b, "DEC rate %.2fx, expected %.2fx", decRate, wantDec); fails.push_back(b); }
  }
  const double trueBl = W.decBacklashArcsec / (W.decX * 15.04);
  // Resolution: about 0.3 px of movement (seeing noise on the start and end positions) at guide speed.
  const double blTol = std::max(1.0 + 0.15 * sc.expectBacklashS, 0.3 * W.pxArcsec / (W.decX * 15.04));
  if (sc.expectBacklashS >= 0 && fabs(decBacklashMs / 1000.0 - sc.expectBacklashS) > blTol) {
    snprintf(b, sizeof b, "backlash measured %.1f s, true %.1f s", decBacklashMs / 1000.0, trueBl); fails.push_back(b);
  }
  if (sc.expectCal && !sc.stopsHolding && (rms < 0 || rms > sc.maxHoldArcmin)) { snprintf(b, sizeof b, "holding error %.2f' RMS (limit %.1f')", rms, sc.maxHoldArcmin); fails.push_back(b); }
  // Without a meridian flip, a "wrong way" recalibration is a false alarm.
  bool flips = false;
  for (auto& e : sc.events) flips |= e.kind == 2;
  if (!flips && logHas("wrong way")) fails.push_back("false \"wrong way\" recalibration");
  if (sc.autoStart && sc.expectCal) {
    int n = 0;
    for (auto& l : logSeen) n += l.find("Start by itself: the mount is connected") != std::string::npos;
    const int want = strcmp(sc.name, "pc-power-cut-override") ? 1 : 0;  // there: the user starts it
    if (n != want) { snprintf(b, sizeof b, "started by itself %d times (want %d)", n, want); fails.push_back(b); }
    if (!sc.stopsHolding && !followT) fails.push_back("no note on the flash that it was following the Sun");
  }
  if (sc.expectNoLog && logHas(sc.expectNoLog)) { snprintf(b, sizeof b, "log line \"%s\" (not expected)", sc.expectNoLog); fails.push_back(b); }
  if (sc.expectAp >= 0 && apIsOn != (sc.expectAp == 1)) { snprintf(b, sizeof b, "SolarFinder WiFi %s at the end", apIsOn ? "on" : "off"); fails.push_back(b); }
  if (!strcmp(sc.name, "pc-stop-clears") && followT) fails.push_back("the following-the-Sun note wasn't cleared by Stop");
  if ((!strcmp(sc.name, "pc-stop-clears") || !strcmp(sc.name, "air-auto-stop")) && W.trackRate != 0)
    fails.push_back("Stop left the mount tracking at the solar rate");
  if (sc.expectLog && !logHas(sc.expectLog)) { snprintf(b, sizeof b, "no log line \"%s\"", sc.expectLog); fails.push_back(b); }

  if (sc.expectMain < 0 && targetSet()) fails.push_back("a target was saved with nobody answering and no Sun in the subs");
  if (sc.expectMain > 0) {
    // Where the main camera sees the Sun with the finder holding it on the saved target.
    double x = 0, y = 0, r = 0;
    if (targetSet()) mainSunPos(cfg.targetX, cfg.targetY, &x, &y, &r);
    const double nx = std::max(0.0, std::min((double)W.mainW, x)), ny = std::max(0.0, std::min((double)W.mainH, y));
    const double off = hypot(x - W.mainW / 2.0, y - W.mainH / 2.0), shortSide = std::min(W.mainW, W.mainH);
    if (!targetSet()) { snprintf(b, sizeof b, "no target saved (check: %s)", mc.msg); fails.push_back(b); }
    else if (hypot(x - nx, y - ny) >= r) { snprintf(b, sizeof b, "Sun not in the main camera's picture (at %.0f, %.0f)", x, y); fails.push_back(b); }
    else if (sc.expectMain == 2 && off > 0.1 * shortSide) { snprintf(b, sizeof b, "Sun %.0f px from the main camera's middle", off); fails.push_back(b); }
    if (W.mainMode == 2 && mainUserSubs > sc.maxSubs) { snprintf(b, sizeof b, "the user took %d subs", mainUserSubs); fails.push_back(b); }
    if (W.mainKey && !mainFinderSubs) fails.push_back("the finder took no Previews itself");
    if (W.mainExpEnd > 0 && fabs(W.mainExpS - W.mainExpEnd) > 1e-6) { snprintf(b, sizeof b, "the app's exposure left at %.4f s, not %.4f s", W.mainExpS, W.mainExpEnd); fails.push_back(b); }
    if (W.mainLearnUs && shootLearnedUs() != W.mainLearnUs) { snprintf(b, sizeof b, "learned exposure %u us, not %u", (unsigned)shootLearnedUs(), (unsigned)W.mainLearnUs); fails.push_back(b); }
    if (simEcho || !fails.empty()) printf("  main camera: %s; Sun at %.0f, %.0f r %.0f in %dx%d; %d subs\n", mc.msg, x, y, r, W.mainW, W.mainH, mainSubsTaken);
  }
  char cen[16] = "  -";
  if (firstCentredS >= 0) snprintf(cen, sizeof cen, "%3.0f min", firstCentredS / 60);
  printf("%-13s %-4s cal %-3s RA %.2fx DEC %.2fx  backlash %4.1f s (true %4.1f)  centred at %s  hold %4.2f' RMS %4.2f' max\n"
         "              %s\n",
         sc.name, fails.empty() ? "PASS" : "FAIL", calOk ? "ok" : "no", raRate, decRate, decBacklashMs / 1000.0, trueBl,
         cen, rms < 0 ? 0 : rms, mx, sc.what);
  for (auto& f : fails) printf("               - %s\n", f.c_str());
  return fails.empty() ? 0 : 1;
}

static const Scenario SCENARIOS[] = {
  {"basic", "EQ mount, camera turned 30 deg, 0.5x, Sun 40 px off after the GoTo",
   [](World& w) { w.rotDeg = 30; }, 3600, {{5, 0, 40, -25}}},
  {"rotated", "camera turned 125 deg and mirrored (other side of the pier)",
   [](World& w) { w.rotDeg = 125; w.mirror = -1; }, 3600, {{5, 0, -35, 30}}},
  {"slow-guide", "0.25x guide speed, RA- slower (0.25x vs 0.75x RA+)",
   [](World& w) { w.raPlusX = 0.75; w.raMinusX = 0.25; w.decX = 0.25; }, 6000, {{5, 0, 30, 20}}},
  {"fast-guide", "1x guide speed",
   [](World& w) { w.raPlusX = w.raMinusX = w.decX = 1.0; }, 2400, {{5, 0, 50, 40}}},
  {"backlash", "DEC backlash 5 s at 0.5x (37.6 arcsec), plus DEC drift",
   [](World& w) { w.decBacklashArcsec = 0.5 * 15.04 * 5; w.driftDec = 0.4; }, 3600, {{5, 0, 30, -30}},
   false, true, 5.0},
  {"big-backlash", "DEC backlash 20 s at 0.5x",
   [](World& w) { w.decBacklashArcsec = 0.5 * 15.04 * 20; w.driftDec = -0.3; }, 4800, {{5, 0, -30, 25}},
   false, true, 20.0},
  {"drift-pe", "poor polar alignment and 15 arcsec periodic error",
   [](World& w) { w.driftRa = 0.6; w.driftDec = 0.8; w.peArcsec = 15; }, 3600, {{5, 0, 25, 25}}},
  {"ra-only", "tracker with no DEC drive, RA only on",
   [](World& w) { w.decWired = false; w.rotDeg = 60; }, 3000, {{5, 0, 15 + 1.3, 26 - 0.75}}, true, true, -1, 1.0},
  {"ra-only-dec", "tracker, RA only, Sun 6 px off in DEC: centres along RA, says to set DEC by hand",
   [](World& w) { w.decWired = false; w.rotDeg = 60; }, 3000, {{5, 0, 15 - 5.2, 26 + 3}}, true, true, -1, 1.0, "Adjust DEC by hand"},
  {"ra-only-flip", "tracker, RA only, meridian flip while holding: recalibrates by itself",
   [](World& w) { w.decWired = false; w.rotDeg = 60; }, 4800, {{5, 0, 16.3, 25.2}, {1800, 2, 12, 20}}, true, true, -1, 1.0, "moved the wrong way"},
  {"hold-drift", "long hold against strong drift: no false wrong-way alarms",
   [](World& w) { w.driftRa = 1.5; w.driftDec = -1.2; w.peArcsec = 20; w.pePeriodS = 600; }, 7200, {{5, 0, 20, 15}}, false, true, -1, 1.0},
  {"no-dec-drive", "tracker with no DEC drive, RA only off: calibration must fail clearly",
   [](World& w) { w.decWired = false; }, 1500, {{5, 0, 30, 10}}, false, false, -1, 99, "DEC+ moved the sun only"},
  {"bump", "mount knocked 40 px while holding: waits, then takes over again",
   [](World& w) {}, 5400, {{5, 0, 30, 20}, {2400, 1, 40, -15}}, false, true, -1, 1.0, "the mount was moved"},
  {"flip", "meridian flip while holding (picture turns 180 deg): recalibrates by itself",
   [](World& w) { w.rotDeg = 10; }, 5400, {{5, 0, 30, 20}, {2400, 2, 15, -10}}, false, true, -1, 1.0, "moved the wrong way"},
  {"seeing", "bad seeing: the Sun's centre jitters 0.5 px",
   [](World& w) { w.seeingPx = 0.5; }, 3600, {{5, 0, 30, 20}}, false, true, -1, 1.5},
  {"seeing-flip", "bad seeing and a meridian flip: the wrong-way check is slower but still recalibrates",
   [](World& w) { w.seeingPx = 0.5; w.rotDeg = 10; }, 6000, {{5, 0, 30, 20}, {2400, 2, 15, -10}}, false, true, -1, 1.5, "moved the wrong way"},
  // PC mode: the finder finds the Sun itself (6 Dec, 11:30 UTC, near London: the Sun at about 15 deg).
  {"pc-basic", "PC mode: mount pointed north by eye (2 deg E, 1.5 deg S out), Find, calibrate by slews, hold",
   [](World& w) { w.rotDeg = 30; }, 2400, {}, false, true, -1, 1.0, "Calibration saved", true},
  {"pc-search", "PC mode: mount 9 deg out (rough compass): the Sun found by the search spiral",
   [](World& w) { w.alignE = -7; w.alignN = 5.5; w.rotDeg = 200; w.mirror = -1; }, 2400, {}, false, true, -1, 1.0, "by the search", true},
  {"pc-too-far", "PC mode: mount 30 deg out: the search gives up with a clear message",
   [](World& w) { w.alignE = 30; w.alignN = -10; }, 1800, {}, false, false, -1, 99, "Sun not found within 20 deg", true},
  {"pc-rate", "PC mode: the driver says 0.5x but pulses move 0.35x: holding copes",
   [](World& w) { w.raPlusX = w.decX = 0.35; w.driftRa = 0.5; w.driftDec = -0.4; }, 3600, {}, false, true, -1, 1.0, nullptr, true},
  {"pc-flip", "PC mode: meridian flip while holding: side of pier changes, calibrates again by slews",
   [](World& w) { w.rotDeg = 80; }, 3600, {{1500, 2, 10, -8}}, false, true, -1, 1.0, "Meridian flip seen", true},
  {"pc-bump", "PC mode: mount knocked 30 px while holding: centres again",
   [](World& w) {}, 3600, {{1500, 1, 30, -20}}, false, true, -1, 1.0, nullptr, true},
  {"pc-seeing", "PC mode: bad seeing (0.5 px) and drift",
   [](World& w) { w.seeingPx = 0.5; w.driftRa = 0.6; w.driftDec = 0.5; }, 3600, {}, false, true, -1, 1.5, nullptr, true},
  {"pc-night", "PC mode at night: refuses, the Sun is below 5 deg",
   [](World& w) { w.epoch0 = sunDaysFromCivil(2026, 12, 6) * 86400.0 + 21 * 3600; }, 300, {}, false, false, -1, 99, "too low", true},
  {"pc-no-site", "PC mode with the driver's site never set (0, 0): refuses and says so",
   [](World& w) { w.lat = 0; w.lon = 0; }, 300, {}, false, false, -1, 99, "site is 0, 0", true},
  // ASIAIR mode: the same, through the ASIAIR's port 4400 (finder on the ASIAIR's hotspot).
  {"pc-zwo", "PC mode, side of pier unknown (-1) at home until the first slew, as the ZWO AM driver; then a meridian flip",
   [](World& w) { w.rotDeg = 80; w.pierUnknownAtHome = true; }, 3600, {{1500, 2, 10, -8}}, false, true, -1, 1.0, "Meridian flip seen", true},
  {"pc-zwo-pulses", "PC mode, guide pulses accepted but ignored (as the ZWO AM driver): the pulse check switches to MoveAxis",
   [](World& w) { w.rotDeg = 50; w.pierUnknownAtHome = true; w.pulsesIgnored = true; w.maRateX = 0.6; }, 3600, {}, false, true, -1, 1.0,
   "holding with MoveAxis", true},
  {"pc-moveaxis-replace", "PC mode, pulses ignored, RA MoveAxis replaces tracking (east and west speeds differ), drift",
   [](World& w) { w.rotDeg = 200; w.pulsesIgnored = true; w.moveAxisReplacesTracking = true; w.driftRa = 0.4; w.driftDec = 0.3; },
   3600, {}, false, true, -1, 1.0, "holding with MoveAxis", true},
  {"pc-no-pulse-no-moveaxis", "PC mode, pulses ignored and no MoveAxis: stops and says so",
   [](World& w) { w.pulsesIgnored = true; w.canMoveAxis = false; }, 1200, {}, false, false, -1, 99, "can't hold the Sun", true},
  // Other drivers (from GSServer's source and EQMOD's documented settings, 6 Dec 2026).
  {"pc-slews-ignored", "PC mode, slews accepted but the mount doesn't move (a stuck driver; GSServer with ASCOM turned off): stops and says so",
   [](World& w) { w.slewsIgnored = true; }, 300, {}, false, false, -1, 99, "didn't go where it was sent", true},
  {"pc-pulses-refused", "PC mode, the driver refuses guide pulses (EQMOD set to guide through the ST-4 port): holds with MoveAxis",
   [](World& w) { w.rotDeg = 120; w.pulsesRefused = true; }, 3600, {}, false, true, -1, 1.0, "Guide pulses refused", true},
  {"pc-no-pulseguide", "PC mode, CanPulseGuide false: holds with MoveAxis without trying pulses",
   [](World& w) { w.canPulse = false; w.driftRa = 0.3; }, 3600, {}, false, true, -1, 1.0, "can't pulse guide", true},
  {"pc-limit", "PC mode, the driver stops tracking at a meridian limit while holding: stops and says so",
   [](World& w) {}, 2400, {{1500, 3, 0, 0}}, false, true, -1, 99, "stopped tracking", true, false, true},
  {"pc-eqmod", "PC mode as EQMOD's simulator: guide rate 0.1x, no solar rate, north pulses go south on pier west; then a flip",
   [](World& w) { w.reportRateX = w.raPlusX = w.decX = 0.1; w.noSolarRate = true; w.pulseDecRevPier = 1; w.rotDeg = 70; w.driftRa = 0.2; },
   4200, {{2000, 2, 10, -8}}, false, true, -1, 1.0, "pulses go south", true},
  {"pc-flip-no-moveaxis", "PC mode, pulses work but no MoveAxis, then a meridian flip: recalibrates without test moves",
   [](World& w) { w.rotDeg = 80; w.canMoveAxis = false; }, 3600, {{1500, 2, 10, -8}}, false, true, -1, 1.0, "Meridian flip seen", true},
  // INDI mode: the same, through an INDI server (StellarMate, Astroberry, Ekos), port 7624.
  {"indi-basic", "INDI mode as INDI's telescope simulator: 'east' pulses go the other way to ASCOM's, 'north' too on pier west",
   [](World& w) { w.rotDeg = 40; w.pulseDecRevPier = 1; }, 2400, {}, false, true, -1, 1.0, "Calibration saved", true, false, false, true},
  {"indi-flip", "INDI mode: meridian flip while holding (side of pier from TELESCOPE_PIER_SIDE): calibrates again",
   [](World& w) { w.rotDeg = 80; w.pulseDecRevPier = 1; w.driftRa = 0.3; }, 3600, {{1500, 2, 10, -8}}, false, true, -1, 1.0, "Meridian flip seen", true, false, false, true},
  {"indi-no-pulses", "INDI mode, a driver with no timed guide pulses: holds with motion at the slowest slew rate",
   [](World& w) { w.canPulse = false; w.rotDeg = 150; }, 3600, {}, false, true, -1, 1.0, "can't pulse guide", true, false, false, true},
  {"indi-no-site", "INDI mode with the mount's site at 0, 0 (Ekos never set it): refuses and says so",
   [](World& w) { w.lat = 0; w.lon = 0; }, 300, {}, false, false, -1, 99, "site is 0, 0", true, false, false, true},
  {"indi-no-server", "INDI mode with no INDI server running (no Ekos profile started): says so",
   [](World& w) { w.serverDown = true; }, 300, {}, false, false, -1, 99, "No INDI server", true, false, false, true},
  {"air-basic", "ASIAIR mode: Find, calibrate by slews and two timed moves, hold with timed moves",
   [](World& w) { w.rotDeg = 30; }, 2400, {}, false, true, -1, 1.0, "Calibration saved", true, true},
  {"air-am3n", "ASIAIR mode as measured on an AM3N (6 Dec 2026): slowest move 1x in RA but about 8x in DEC",
   [](World& w) { w.airDecRateX = 7.9; w.rotDeg = 30; w.seeingPx = 0.3; }, 2400, {}, false, true, -1, 1.0, "Calibration saved", true, true},
  {"air-swapped", "ASIAIR mode: the ASIAIR's east and north go the other way: found by the test moves",
   [](World& w) { w.airSwapE = w.airSwapN = true; w.rotDeg = 140; }, 2400, {}, false, true, -1, 1.0, "swapped", true, true},
  {"air-slow", "ASIAIR mode: slowest move 0.5x, mount 8 deg out (search), drift",
   [](World& w) { w.airRateX = 0.5; w.alignE = 6; w.alignN = -5; w.driftRa = 0.5; w.driftDec = 0.4; }, 3600, {}, false, true, -1, 1.0, "by the search", true, true},
  {"air-low-search", "ASIAIR mode, the Sun 9 deg up and the mount 8 deg out: the search leaves out points below 5 deg, skips the ones the ASIAIR won't go to (below 8 deg: answered OK, no move), and finds the Sun",
   [](World& w) { w.epoch0 = sunDaysFromCivil(2026, 12, 11) * 86400.0 + 14.2 * 3600; w.alignE = -13; w.alignN = 2; w.airHorizonDeg = 8; },
   3600, {}, false, true, -1, 1.0, "by the search", true, true, false, false, 0, 99, false, -1, "Slew failed"},
  {"air-flip", "ASIAIR mode: meridian flip (no side of pier): the wrong-way check recalibrates",
   [](World& w) { w.rotDeg = 80; }, 4800, {{1500, 2, 10, -8}}, false, true, -1, 1.0, "moved the wrong way", true, true},
  {"air-guiding", "ASIAIR mode while the ASIAIR is guiding: refuses",
   [](World& w) { w.airGuiding = true; }, 300, {}, false, false, -1, 99, "stop its guiding first", true, true},
  {"air-no-site", "ASIAIR mode after an ASIAIR restart (site 0, 0): refuses and says so",
   [](World& w) { w.lat = 0; w.lon = 0; }, 300, {}, false, false, -1, 99, "open the ASIAIR app", true, true},
  {"air-goto-fault", "ASIAIR mode, mount refusing every GoTo (code 300): stops with a clear message",
   [](World& w) { w.airGotoFault = true; }, 300, {}, false, false, -1, 99, "refused to slew", true, true},
  // Start by itself (Mount.ino): target saved, nobody presses Find.
  {"air-auto", "Start by itself: ASIAIR restarted (site 0, 0); the app connects 2 min later: it finds and holds with no press",
   [](World& w) { w.lat = 0; w.lon = 0; }, 2400, {{120, 4, 51.5, -0.12}}, false, true, -1, 1.0, "the mount is connected", true, true,
   false, false, 0, 99, true},
  {"air-auto-stop", "Start by itself, then the user presses Stop while it holds: it stays stopped",
   [](World& w) {}, 1500, {{900, 5, 0, 0}}, false, true, -1, 99, "Stopped from the page", true, true, true, false, 0, 99, true},
  {"air-replug", "Start by itself after the finder is unplugged mid-session: the mount already on the Sun, so no GoTo, it just carries on",
   [](World& w) {
     w.epoch0 = sunDaysFromCivil(2026, 12, 6) * 86400.0 + 11.5 * 3600;
     const SunPos s = sunPosition(w.epoch0, w.lat, w.lon, false);
     w.bDec = s.decDeg - w.alignN; w.bRa = s.raHours - w.alignE / 15.0 / World::cosd(s.decDeg); w.pier = 0;
   }, 1500, {}, false, true, -1, 1.0, "the mount is connected", true, true,
   false, false, 0, 99, true, -1, "Slewing to the sun"},
  // The mount lost power while the finder followed the Sun (an HEQ5 with EQMOD wakes believing it's at home).
  {"pc-power-cut", "Start by itself, the mount woke 'at home' 20 min after following the Sun, Sun behind cloud: no GoTo, says why",
   [](World& w) { w.cloud = true; w.followAgoS = 1200; }, 600, {}, false, false, -1, 99, "Didn't start by itself", true, false,
   true, false, 0, 99, true, -1, "Slewing to the sun"},
  {"air-power-cut", "as pc-power-cut through the ASIAIR (a mount without absolute encoders behind it): no GoTo, says why",
   [](World& w) { w.cloud = true; w.followAgoS = 1200; }, 600, {}, false, false, -1, 99, "Didn't start by itself", true, true,
   true, false, 0, 99, true, -1, "Slewing to the sun"},
  {"pc-power-cut-override", "as pc-power-cut, then the user checks the mount is at home and presses Find the Sun: it slews, finds and holds",
   [](World& w) { w.cloud = true; w.followAgoS = 1200; }, 2400, {{60, 12, 0, 0}, {61, 11, 0, 0}}, false, true, -1, 1.0, "press Find the Sun", true, false,
   false, false, 0, 99, true},
  {"pc-later", "Start by itself, the note 40 min old (past the 30 min window), the mount at home: the usual GoTo, finds and holds",
   [](World& w) { w.followAgoS = 40 * 60; }, 2400, {}, false, true, -1, 1.0, "Slewing to the sun", true, false, false, false, 0, 99, true,
   -1, "Didn't start by itself"},
  {"pc-stop-clears", "Following the Sun, then the user presses Stop: the note is cleared (checked at the end)",
   [](World& w) {}, 1500, {{900, 5, 0, 0}}, false, true, -1, 99, "Stopped from the page", true, false, true, false, 0, 99, true},
  {"pc-auto", "Start by itself in PC mode: the driver answers at power-up: finds and holds with no press",
   [](World& w) {}, 2400, {}, false, true, -1, 1.0, "the mount is connected", true, false, false, false, 0, 99, true},
  // First-time setup with the main camera check (MainCam.ino): no target saved at the start.
  {"main-loop", "setup, ASIAIR taking subs on its own: main camera 10' E 6' S of the finder, turned 70 deg: centred by itself",
   [](World& w) { w.rotDeg = 30; w.mainMode = 1; }, 2400, {}, false, true, -1, 1.0, "centred in your main camera", true, true, false, false, 2},
#if MC_READ_SUBS  // only the port 4800 reader sees zipped or cropped subs
  {"main-zip", "as main-loop, the ASIAIR sending its subs zipped: unpacked as they arrive, centred",
   [](World& w) { w.rotDeg = 30; w.mainMode = 1; w.mainZip = true; w.mainRot = -35; }, 2400, {}, false, true, -1, 1.0, "centred in your main camera", true, true, false, false, 2},
#endif
  {"main-single", "setup, the user takes a sub each time the page asks: a test move, then centred (3 subs)",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; }, 2400, {}, false, true, -1, 1.0, "centred in your main camera", true, true, false, false, 2, 3},
  {"main-auto", "as main-single, with the ASIAIR key: the finder takes and saves each Preview itself, the user takes none",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainKey = true; }, 2400, {}, false, true, -1, 1.0, "Main camera Preview taken and saved", true, true, false, false, 2, 0},
  {"main-auto-search", "as main-single-search, with the key: searched and centred with no Previews taken by the user",
   [](World& w) { w.mainAnswers = true; w.rotDeg = 120; w.mainMode = 2; w.mainKey = true; w.mainOffE = -28; w.mainOffN = 28; w.mainFieldArcmin = 40; }, 4800, {}, false, true, -1, 1.0,
   "centred in your main camera", true, true, false, false, 2, 0},
  {"main-auto-learn", "with the key: the first Preview (0.1 s) shows the Sun, then the app is left on 30 s: the finder uses the learned 0.1 s and puts 30 s back after each",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainKey = true; w.mainExpLater = 30; w.mainExpEnd = 30; w.mainLearnUs = 100000; }, 2400, {}, false, true, -1, 1.0, "using 0.1 s from the last Preview", true, true, false, false, 2, 0},
  {"main-auto-default", "with the key, nothing learned and the app left on 30 s: the finder uses its 3 ms start, learns it from the first Preview, puts 30 s back",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainKey = true; w.mainExpS = 30; w.mainExpEnd = 30; w.mainLearnUs = 3000; }, 2400, {}, false, true, -1, 1.0,
   "using the starting exposure", true, true, false, false, 2, 0},
  {"main-auto-default-bad", "as main-auto-default, with a filter that needs 0.05-0.5 ms (OD 3.8 film): 3 ms shows nothing, so no search: the user sets 0.2 ms and saves one, the finder takes the rest",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainKey = true; w.mainExpS = 30; w.mainExpLo = 0.00005; w.mainExpHi = 0.0005; w.mainLearnUs = 200; }, 2400, {}, false, true, -1, 1.0,
   "no Sun at the starting exposure", true, true, false, false, 2, 1, false, -1, "Search step"},
  {"main-single-mirror", "as main-single, main camera mirrored and turned 200 deg: the first move goes wrong, the next sub sorts it",
   [](World& w) { w.rotDeg = 60; w.mainMode = 2; w.mainFlip = -1; w.mainRot = 200; w.mainOffE = -7; w.mainOffN = 12; }, 3000, {}, false, true, -1, 1.0,
   "centred in your main camera", true, true, false, false, 2, 4},
  {"main-single-search", "as main-single, main camera 40' off the finder: searched sub by sub, then centred",
   [](World& w) { w.mainAnswers = true; w.rotDeg = 120; w.mainMode = 2; w.mainOffE = -28; w.mainOffN = 28; w.mainFieldArcmin = 40; }, 4800, {}, false, true, -1, 1.0,
   "centred in your main camera", true, true, false, false, 2, 30},
  {"main-yes-first", "ASIAIR, the user takes a sub and answers Yes before the finder has read it: saved at once, then the sub "
   "shows the Sun off the middle, Centre it is offered and pressed: centred",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainAnswers = true; w.mainAnswerFirst = true; }, 2400, {}, false, true, -1, 1.0,
   "reading subs to check the centring", true, true, false, false, 2, 3},
  {"main-silent-nosun", "ASIAIR saving subs, main camera 40' off, nobody answers (full auto): searched from the saved subs, then centred",
   [](World& w) { w.rotDeg = 120; w.mainMode = 1; w.mainOffE = -28; w.mainOffN = 28; w.mainFieldArcmin = 40; }, 4800, {}, false, true, -1, 1.0,
   "centred in your main camera", true, true, false, false, 2},
#if MC_READ_SUBS  // only the port 4800 reader sees zipped or cropped subs
  {"main-crop", "the user's next subs are a cropped, off-middle area (Focus mode): Sun in the picture, never aimed from the crop",
   [](World& w) { w.rotDeg = 30; w.mainMode = 2; w.mainCropW = 800; w.mainCropH = 600; w.mainCropX = 380; w.mainCropY = 140; w.mainOffE = 6; w.mainOffN = 4; }, 2400, {}, false, true, -1, 1.0,
   "cropped", true, true, false, false, 1},
#endif
  {"main-search", "setup, main camera 55' off the finder (no Sun in its first sub), subs on their own: spiral search, then centred",
   [](World& w) { w.mainAnswers = true; w.rotDeg = 120; w.mainMode = 1; w.mainOffE = -39; w.mainOffN = 39; w.mainFieldArcmin = 40; }, 3600, {}, false, true, -1, 1.0,
   "Search step", true, true, false, false, 2},
  {"main-mirror", "setup, main camera mirrored (diagonal) and turned 200 deg, subs on their own: centred",
   [](World& w) { w.rotDeg = 60; w.mainMode = 1; w.mainFlip = -1; w.mainRot = 200; w.mainOffE = -7; w.mainOffN = 12; }, 2400, {}, false, true, -1, 1.0,
   "centred in your main camera", true, true, false, false, 2},
  {"main-closeup", "setup, close-up main camera (12' field) on the disc: all bright, saved as in view",
   [](World& w) { w.mainMode = 1; w.mainFieldArcmin = 12; w.mainOffE = 3; w.mainOffN = 2; }, 2400, {}, false, true, -1, 1.0,
   "fills your main camera", true, true, false, false, 1},
  {"main-closeup-off", "setup, close-up main camera (12' field) 25' off: dark, searched, then the edge is found and centred on",
   [](World& w) { w.mainAnswers = true; w.mainMode = 1; w.mainFieldArcmin = 12; w.mainOffE = 18; w.mainOffN = -17; }, 3600, {}, false, true, -1, 1.0,
   "Search step", true, true, false, false, 1},
  {"main-air-ask", "setup with the ASIAIR: the page asks, the user answers; main camera 45' off: searched with answers",
   [](World& w) { w.rotDeg = 30; w.mainMode = 3; w.mainOffE = 32; w.mainOffN = 32; w.mainFieldArcmin = 30; }, 3600, {}, false, true, -1, 1.0,
   "Search step", true, true, false, false, 1},
  {"main-pc-ask", "setup in PC mode: the page asks, the user answers; main camera 45' off: searched with answers",
   [](World& w) { w.rotDeg = 30; w.mainMode = 3; w.mainOffE = 32; w.mainOffN = 32; w.mainFieldArcmin = 30; }, 3600, {}, false, true, -1, 1.0,
   "Search step", true, false, false, false, 1},
  {"main-visual", "visual, ASIAIR mount: asked about the eyepiece (30' field, 20' off, mirrored by a diagonal), then centred by eye with the arrows, Done",
   [](World& w) { w.rotDeg = 30; w.mainMode = 4; w.mainOffE = 14; w.mainOffN = -14; w.mainFieldArcmin = 30; w.mainFlip = -1; w.mainRot = 130; }, 3600, {}, false, true, -1, 1.0,
   "Framing saved", true, true, false, false, 2},
  {"main-st4", "setup with ST-4: start with no target, calibrate, hold the middle, the user answers; main camera 20' off",
   [](World& w) { w.rotDeg = 30; w.mainMode = 3; w.mainOffE = 14; w.mainOffN = -14; w.mainFieldArcmin = 30; }, 5400, {{5, 0, 30, -20}}, false, true, -1, 1.0,
   "is in your main camera", false, false, false, false, 1},
  // The finder's own WiFi (Mount.ino apKeep): off once the second network and the mount link work, with safety nets.
  {"ap-off", "SolarFinder WiFi: no phone on it, mount linked, finder stopped: turns itself off",
   [](World& w) { w.rotDeg = 30; }, 2400, {{0, 6, 0, 0}, {1500, 5, 0, 0}}, false, true, -1, 99, "SolarFinder WiFi off", true, true, true,
   false, 0, 99, false, 0},
  {"ap-phone", "SolarFinder WiFi: a phone stays on it: never turned off by itself",
   [](World& w) { w.rotDeg = 30; }, 2400, {{1500, 5, 0, 0}}, false, true, -1, 99, nullptr, true, true, true,
   false, 0, 99, false, 1, "SolarFinder WiFi off"},
  {"ap-holding", "SolarFinder WiFi: no phone, the finder holding the Sun: turns itself off once it holds steadily",
   [](World& w) { w.rotDeg = 30; }, 2400, {{0, 6, 0, 0}}, false, true, -1, 1.0, "SolarFinder WiFi off", true, true, false,
   false, 0, 99, false, 0},
  {"ap-button-lost", "Turn it off now while holding, then the second network lost 60 s: SolarFinder WiFi back on",
   [](World& w) { w.rotDeg = 30; }, 2400, {{600, 9, 0, 0}, {1600, 7, 0, 0}, {1660, 8, 0, 0}}, false, true, -1, 99, "SolarFinder WiFi back on", true, true, true,
   false, 0, 99, false, 1},
  {"ap-blip", "Turn it off now, then the second network drops for 10 s: SolarFinder WiFi stays off",
   [](World& w) { w.rotDeg = 30; }, 2400, {{600, 9, 0, 0}, {1600, 7, 0, 0}, {1610, 8, 0, 0}}, false, true, -1, 99, "SolarFinder WiFi off", true, true, true,
   false, 0, 99, false, 0, "SolarFinder WiFi back on"},
  {"ap-keep", "Keep it on, then no phone and the finder stopped: stays on until the next power-up",
   [](World& w) { w.rotDeg = 30; }, 2400, {{0, 6, 0, 0}, {60, 10, 0, 0}, {1500, 5, 0, 0}}, false, true, -1, 99, "kept on", true, true, true,
   false, 0, 99, false, 1, "SolarFinder WiFi off"},
};

// Replays a file of real port-4800 replies (each an 80-byte header and its payload, as saved from an ASIAIR)
// through the finder's own reader and analysis:   ./run.sh replay FILE
static int replaySubs(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("can't open %s\n", path); return 1; }
  int subs = 0;
  while (fread(rd.hdr, 1, 80, f) == 80) {
    if (be16(rd.hdr) != 963) { printf("not the image port format\n"); return 1; }
    mcBeginPayload();
    printf("reply: id %d, %u bytes, %dx%d, big-endian %d -> %s\n", rd.hdr[15], (unsigned)rd.left, be16(rd.hdr + 16), be16(rd.hdr + 18),
           rd.hdr[12], rd.st == McRdSt::SKIP ? "skipped" : "image");
    const bool image = rd.st != McRdSt::SKIP;
    static uint8_t buf[2048];
    bool ok = true;
    while (rd.left) {
      const size_t n = fread(buf, 1, std::min((uint32_t)sizeof(buf), rd.left), f);
      if (!n) { printf("file ends early\n"); return 1; }
      if (rd.st == McRdSt::DATA && !rd.hashPos && n >= 2 && buf[0] == 'P' && buf[1] == 'K') { rd.zip = true; rd.st = McRdSt::ZHDR; }
      if (ok && !mcPayload(buf, n)) { printf("reader error: %s\n", mcReadErr); ok = false; }
      rd.left -= n;
    }
    if (!image) { if (rd.note[0]) printf("  text: %s\n", rd.note); continue; }
    if (!ok) return 1;
    printf("  zipped %d, %d bytes per pixel, grid %dx%d cells of %d px, full %d\n", rd.zip, rd.bpp, mcGrid.gw, mcGrid.gh, mcGrid.bs, mcGrid.full());
    if (!mcGrid.full()) { printf("  the sub was shorter than its size\n"); return 1; }
    const MainView v = mainAnalyse(mcGrid, 0);
    printf("  analysis: %s (%s), levels %.0f / %.0f / %.0f, disc at %.0f, %.0f r %.0f\n", mainKindName(v.kind), v.why, v.lo, v.med, v.hi, v.cx, v.cy, v.r);
    subs++;
    mcGrid.end();
  }
  return subs ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc > 2 && !strcmp(argv[1], "replay")) return replaySubs(argv[2]);
  const char* only = argc > 1 ? argv[1] : nullptr;
  const bool verbose = argc > 2 && !strcmp(argv[2], "-v");
  int fails = 0, n = 0;
  for (const Scenario& sc : SCENARIOS) {
    if (only && strcmp(only, sc.name)) continue;
    // One fresh firmware per scenario: run each in a child process.
    fflush(stdout);
    const pid_t pid = getenv("SIM_NOFORK") ? 0 : fork();
    if (pid == 0 && getenv("SIM_NOFORK")) return runScenario(sc, verbose);
    if (pid == 0) { const int r = runScenario(sc, verbose); fflush(stdout); _exit(r); }
    int st = 0;
    waitpid(pid, &st, 0);
    n++;
    if (!WIFEXITED(st) || WEXITSTATUS(st)) fails++;
  }
  printf("\n%d of %d scenarios passed\n", n - fails, n);
  return fails ? 1 : 0;
}
