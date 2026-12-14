// Checks the finder's INDI mode against a real INDI server, from the Mac.
//
// It compiles the firmware's own SolarFinder/MountIndi.ino unchanged, with small stand-ins for the Arduino
// pieces it uses (a real TCP socket for WiFiClient), and makes the same Alpaca-style requests PC mode makes
// (Mount.ino), so what's tested is the code that runs on the board.
//
//   c++ -std=c++17 -I SolarFinder tools/indi_check.cpp -o /tmp/indi_check
//   /tmp/indi_check --host 127.0.0.1                 read only
//   /tmp/indi_check --host 127.0.0.1 --move --pretend-ha -1      slew to a pretend Sun, pulse, move, abort
//   --site 51.5,-0.1   sets the mount's site first if it's 0, 0 (what Ekos does when it connects)
//
// Moves are only sent to a device whose name says it is a simulator, unless --real-mount is given as well
// (then it asks for MOVE to be typed twice: the owner at the scope, the main scope's solar filter on or the
// scope capped).
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <string>

// ---- Arduino stand-ins ----
static uint32_t millis() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count();
}
static void delay(uint32_t ms) { usleep(ms * 1000); }
template <typename T, typename A, typename B> static T constrain(T v, A lo, B hi) { return v < (T)lo ? (T)lo : v > (T)hi ? (T)hi : v; }

struct IPAddress {
  uint32_t a = 0;
  bool fromString(const char* s) { in_addr x; if (inet_pton(AF_INET, s, &x) != 1) return false; a = x.s_addr; return true; }
  operator uint32_t() const { return a; }
  std::string toString() const { char b[20]; in_addr x; x.s_addr = a; inet_ntop(AF_INET, &x, b, sizeof b); return b; }
};

struct WiFiClass {
  bool hostByName(const char* h, IPAddress& ip) {
    addrinfo hints{}, *r = nullptr;
    hints.ai_family = AF_INET;
    if (getaddrinfo(h, nullptr, &hints, &r) || !r) return false;
    ip.a = ((sockaddr_in*)r->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(r);
    return true;
  }
} WiFi;

static std::string sentLog;  // everything sent, for --show-xml

class WiFiClient {
  int fd = -1;
 public:
  bool connect(const IPAddress& ip, uint16_t port, uint32_t) {
    stop();
    fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = ip.a;
    if (::connect(fd, (sockaddr*)&sa, sizeof sa)) { stop(); return false; }
    return true;
  }
  bool connected() {
    if (fd < 0) return false;
    char c;
    const int n = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    if (n == 0) { stop(); return false; }
    return true;
  }
  int available() { int n = 0; if (fd < 0 || ioctl(fd, FIONREAD, &n)) return 0; return n; }
  int read() { unsigned char c; return fd >= 0 && recv(fd, &c, 1, 0) == 1 ? c : -1; }
  int printf(const char* f, ...) {
    char b[1024];
    va_list a; va_start(a, f); const int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    if (fd >= 0) send(fd, b, n, 0);
    sentLog += b;
    return n;
  }
  void stop() { if (fd >= 0) close(fd); fd = -1; }
};

// ---- What MountIndi.ino uses from the rest of the firmware ----
enum class Drive : uint8_t { ST4 = 0, ALPACA = 1, ASIAIR = 2, INDI = 3 };
constexpr uint16_t INDI_PORT = 7624;
struct { uint8_t drive = 3; char host[40] = ""; } pc;
struct {
  IPAddress ip;
  uint16_t port = 0;
  int dev = 0;
  bool open = false;
  char name[40] = "";
  char err[160] = "";
} al;
static char alBuf[1600];

#include "../SolarFinder/MountIndi.ino"
#include "AlpacaParse.h"
#include "SunPos.h"

// ---- The checks ----
static bool call(const char* m, const char* what, const char* params = nullptr, uint32_t t = 2000) {
  const bool ok = indiCall(m, what, params, t);
  return ok;
}
static bool num(const char* what, double* v) { return call("GET", what) && apNumber(alBuf, "Value", v); }
static bool boo(const char* what, bool* v) { return call("GET", what) && apBool(alBuf, "Value", v); }
static void show(const char* what) {
  if (call("GET", what)) printf("  %-24s %s\n", what, alBuf);
  else printf("  %-24s error: %s\n", what, al.err);
}
static void pump(uint32_t ms) { indiPump(ms); }

static bool waitSlew(double* secs) {
  const uint32_t t0 = millis();
  pump(300);
  bool s = true;
  while (millis() - t0 < 180000) {
    if (!boo("slewing", &s)) return false;
    if (!s) break;
    pump(250);
  }
  *secs = (millis() - t0) / 1000.0;
  pump(1500);  // settle, as the firmware does
  return !s;
}

static void where(double* ra, double* dec) { num("rightascension", ra); num("declination", dec); }
static double offArcmin(double ra, double dec, double tra, double tdec) {
  const double dRa = (fmod(ra - tra + 36.0, 24.0) - 12.0) * 15.0 * cos(dec * M_PI / 180);
  return hypot(dRa, dec - tdec) * 60;
}

static void slewCheck(const char* label, double ra, double dec) {
  char p[80];
  snprintf(p, sizeof p, "RightAscension=%.6f&Declination=%.5f", ra, dec);
  const uint32_t t0 = millis();
  if (!call("PUT", "slewtocoordinatesasync", p, 5000)) { printf("  %s: refused: %s\n", label, al.err); return; }
  const uint32_t acc = millis() - t0;
  double secs = 0;
  if (!waitSlew(&secs)) { printf("  %s: slewing never ended (%s)\n", label, al.err); return; }
  double r, d, pier = -9;
  where(&r, &d);
  num("sideofpier", &pier);
  printf("  %s: accepted in %u ms; done after %.1f s; now RA %.4f h Dec %.3f (%.2f' from the target); side of pier %.0f\n", label,
         (unsigned)acc, secs, r, d, offArcmin(r, d, ra, dec), pier);
}

static bool typed(const char* prompt) {
  printf("%s Type MOVE: ", prompt);
  fflush(stdout);
  std::string s;
  std::getline(std::cin, s);
  return s == "MOVE";
}

int main(int argc, char** argv) {
  bool move = false, real = false, showXml = false;
  double pretendHa = NAN, siteLat = NAN, siteLon = NAN;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "--host" && i + 1 < argc) strlcpy(pc.host, argv[++i], sizeof pc.host);
    else if (a == "--move") move = true;
    else if (a == "--real-mount") real = true;
    else if (a == "--show-xml") showXml = true;
    else if (a == "--pretend-ha" && i + 1 < argc) pretendHa = atof(argv[++i]);
    else if (a == "--site" && i + 1 < argc) sscanf(argv[++i], "%lf,%lf", &siteLat, &siteLon);
    else { fprintf(stderr, "usage: indi_check --host H[:port] [--site lat,lon] [--move [--pretend-ha H] [--real-mount]] [--show-xml]\n"); return 2; }
  }
  if (!pc.host[0]) strlcpy(pc.host, "127.0.0.1", sizeof pc.host);

  if (!indiOpen()) { printf("Open: %s\n", al.err); return 1; }
  printf("INDI server %s:%u, mount device '%s'\n", al.ip.toString().c_str(), al.port, inSt.dev[inDev]);
  bool conn = false;
  boo("connected", &conn);
  if (!conn) {
    printf("Connecting the mount's driver…\n");
    if (!call("PUT", "connected", "Connected=True", 15000)) { printf("  %s\n", al.err); return 1; }
  }
  double lat = 0, lon = 0;
  num("sitelatitude", &lat);
  num("sitelongitude", &lon);
  if (fabs(lat) < 0.01 && fabs(lon) < 0.01 && !std::isnan(siteLat)) {
    printf("Site is 0, 0: setting %.3f, %.3f (as Ekos does)\n", siteLat, siteLon);
    sendNumbers("GEOGRAPHIC_COORD", "LAT", siteLat, "LONG", siteLon < 0 ? siteLon + 360 : siteLon);
    pump(1000);
  }

  printf("\nThe answers PC mode gets (Alpaca names, from INDI):\n");
  const char* reads[] = {"connected", "sitelatitude", "sitelongitude", "utcdate", "equatorialsystem", "canslewasync", "canpulseguide",
                         "trackingrates", "sideofpier", "canmoveaxis?Axis=0", "canmoveaxis?Axis=1", "guideraterightascension",
                         "guideratedeclination", "atpark", "tracking", "slewing", "rightascension", "declination"};
  for (const char* r : reads) show(r);
  num("sitelatitude", &lat);
  num("sitelongitude", &lon);
  char t[48] = "";
  call("GET", "utcdate");
  apString(alBuf, "Value", t, sizeof t);
  const double u = sunParseIsoUtc(t);
  double eq = 1;
  num("equatorialsystem", &eq);
  const SunPos s = sunPosition(u, lat, lon, eq == 2);
  printf("\nSun from the mount's site and the rig's clock: RA %.4f h, Dec %.3f, alt %.1f\n", s.raHours, s.decDeg, s.altDeg);
  if (!move) return 0;

  const bool sim = strstr(inSt.dev[inDev], "Simulator") != nullptr;
  if (!sim && !real) { printf("'%s' isn't a simulator: no moves without --real-mount.\n", inSt.dev[inDev]); return 1; }
  if (!sim && !typed("REAL MOUNT. Solar filter on or scope capped, and you're at the scope?")) return 1;
  double ra = s.raHours, dec = s.decDeg;
  if (!std::isnan(pretendHa)) {
    // Local sidereal time from the Sun's hour angle: HA = LST - RA.
    const double jd = u / 86400.0 + 2440587.5, d = jd - 2451545.0;
    const double gmst = fmod(18.697374558 + 24.06570982441908 * d, 24.0);
    const double lst = fmod(gmst + lon / 15.0 + 48, 24.0);
    ra = fmod(lst - pretendHa + 48, 24.0);
    const double h = pretendHa * 15 * M_PI / 180, la = lat * M_PI / 180, de = dec * M_PI / 180;
    const double alt = asin(sin(la) * sin(de) + cos(la) * cos(de) * cos(h)) * 180 / M_PI;
    printf("Pretend Sun: RA %.4f h, Dec %.3f (%.1f h from the meridian, altitude %.0f deg)\n", ra, dec, pretendHa, alt);
    if (alt < 10) { printf("That's below 10 deg: choose another --pretend-ha.\n"); return 1; }
  } else if (s.altDeg < 10) {
    printf("The Sun is below 10 deg: use --pretend-ha.\n");
    return 1;
  }
  if (!sim && !typed("A full slew follows. Mount clear, no scope on it, hand near the power?")) return 1;

  printf("\nMoves (the firmware's order):\n");
  bool parked = false;
  if (boo("atpark", &parked) && parked) {
    printf("  unparking: %s\n", call("PUT", "unpark", nullptr, 30000) ? "done" : al.err);
  }
  printf("  tracking on: %s\n", call("PUT", "tracking", "Tracking=True") ? "ok" : al.err);
  printf("  solar rate: %s\n", call("PUT", "trackingrate", "TrackingRate=2") ? "ok" : al.err);
  pump(500);
  printf("  track mode now: solar %.0f, sidereal %.0f; tracking %.0f\n", iv("TELESCOPE_TRACK_MODE.TRACK_SOLAR", -1),
         iv("TELESCOPE_TRACK_MODE.TRACK_SIDEREAL", -1), iv("TELESCOPE_TRACK_STATE.TRACK_ON", -1));
  slewCheck("slew to the Sun", ra, dec);
  slewCheck("calibration slew 0.5 deg north", ra, dec + 0.5);
  slewCheck("calibration slew 0.5 deg east", ra - 0.5 / 15 / cos((dec + 0.5) * M_PI / 180), dec + 0.5);
  slewCheck("back to the Sun", ra, dec);

  double grRa = 0, grDec = 0;
  num("guideraterightascension", &grRa);
  num("guideratedeclination", &grDec);
  printf("  guide rates: RA %.2f\"/s, Dec %.2f\"/s; pulses of 2000 ms:\n", grRa * 3600, grDec * 3600);
  const char* names[] = {"north", "south", "east", "west"};
  for (int dir = 0; dir < 4; dir++) {
    double r0, d0, r1, d1;
    pump(500);
    where(&r0, &d0);
    char p[48];
    snprintf(p, sizeof p, "Direction=%d&Duration=2000", dir);
    const uint32_t t0 = millis();
    const bool ok = call("PUT", "pulseguide", p, 5000);
    const uint32_t rep = millis() - t0;
    pump(2600);
    where(&r1, &d1);
    const double dRa = (fmod(r1 - r0 + 36.0, 24.0) - 12.0) * 15 * 3600 * cos(d1 * M_PI / 180), dDec = (d1 - d0) * 3600;
    printf("    %-5s: %s after %4u ms; moved RA %+6.1f\" Dec %+6.1f\" (expected about %.1f\")\n", names[dir], ok ? "reply" : al.err,
           (unsigned)rep, dRa, dDec, (dir < 2 ? grDec : grRa * cos(d1 * M_PI / 180)) * 3600 * 2);
  }
  printf("  MoveAxis (motion at the slowest slew rate), 3 s each:\n");
  for (int axis = 0; axis < 2; axis++) {
    double r0, d0, r1, d1;
    where(&r0, &d0);
    char p[48];
    snprintf(p, sizeof p, "Axis=%d&Rate=0.004178", axis);
    const bool ok = call("PUT", "moveaxis", p);
    pump(3000);
    snprintf(p, sizeof p, "Axis=%d&Rate=0", axis);
    call("PUT", "moveaxis", p);
    pump(1500);
    where(&r1, &d1);
    const double dRa = (fmod(r1 - r0 + 36.0, 24.0) - 12.0) * 15 * 3600 * cos(d1 * M_PI / 180), dDec = (d1 - d0) * 3600;
    printf("    axis %d (+): %s; moved RA %+7.1f\" Dec %+7.1f\"; slew rate now %d (restored on the next GoTo)\n", axis, ok ? "ok" : al.err, dRa,
           dDec, slewRateNow());
  }
  {
    char p[80];
    snprintf(p, sizeof p, "RightAscension=%.6f&Declination=%.5f", fmod(ra + 2, 24.0), dec + 10);
    call("PUT", "slewtocoordinatesasync", p, 5000);
    pump(1000);
    bool s1 = false;
    boo("slewing", &s1);
    call("PUT", "abortslew");
    pump(1500);
    bool s2 = true;
    boo("slewing", &s2);
    printf("  abort: slewing %s before, %s after abortslew; slew rate %d\n", s1 ? "true" : "false", s2 ? "true" : "false", slewRateNow());
  }
  slewCheck("back to the Sun", ra, dec);
  bool tr = false;
  boo("tracking", &tr);
  printf("  tracking at the end: %s\n", tr ? "on" : "off");
  if (showXml) printf("\nSent:\n%s", sentLog.c_str());
  return 0;
}
