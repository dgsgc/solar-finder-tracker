// Solar Finder: centres the sun in a co-aligned finder camera and keeps it there by
// sending ST-4 guide pulses to any EQ or harmonic mount (RA and DEC), or, in PC mode, ASCOM Alpaca
// requests to the PC's mount driver (Mount.ino). docs/mount-modes.md has the three ways to use it.
//
// Board: AI-Thinker ESP32-CAM with PSRAM. Camera: OV2640 + 16 mm M12 lens behind ND5 solar film.
// ST-4: 4-channel relay module (low-level trigger) or the shared opto interface (HARDWARE.md §1),
// driven by the shared St4 library. ST4_ACTIVE_LOW in Config.h picks which.
//
// How it works (ST-4 mode)
//  - Press Start, then get the sun into the finder's ~13 x 10 degree field (ASIAIR or handset GoTo Sun,
//    or the pinhole sight). ST-4 moves only at guide rate, so the finder does not search. It waits
//    (WAITING), says "Sun found: stop the GoTo" when the disc appears, and takes over once the sun has
//    been still for 3 s (the GoTo has stopped). A sudden jump while it works sends it back to waiting.
//  - Then, if there is no saved calibration it first calibrates. It pulses RA+, RA-, DEC+ and DEC-
//    in turn until the sun has moved a few pixels, and measures direction and speed for each.
//    That works on any mount, guide rate, camera orientation or side of the pier.
//  - Then it measures the sun's centroid, works out the RA and DEC pulse lengths that move it onto
//    the target, pulses, waits to settle, and repeats. Once centred it keeps checking (hold mode).
//  - "Set target" (first-time setup): centre the sun in the MAIN camera by hand, then set the target,
//    so the finder holds the sun where the main camera needs it. The finder doesn't have to be
//    perfectly aligned. From the button it counts down first (hands off), then averages for 2 s.
//  - Recalibrate after a meridian flip, or after moving or rotating the finder.
// PC mode (Mount.ino): Start finds the sun itself (slew + search), calibrates with two test slews,
// centres, holds, and recalibrates by itself after a meridian flip.
//
// Case controls (Panel.ino): an optional 128x64 I2C OLED on GPIO 3/1 (the serial pins; the USB serial
// console is off while a screen is connected) and one button on GPIO12:
//   press = start / stop, hold 1.5 s = menu (in the menu: press = next, hold = choose).
// Web UI (setup, settings, firmware updates): join WiFi AP_SSID and open http://sft.local (or http://192.168.4.1)

#include <functional>
#include <Arduino.h>
#include <WiFi.h>
#include "QuickServer.h"
#include <Preferences.h>
#include <Update.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <math.h>
#include <stdarg.h>
#include "esp_camera.h"
#include "img_converters.h"
#include <St4.h>
#include "Config.h"
#include "SunDetect.h"
#include "SkyBody.h"
#include "MoonLimb.h"
#include "PointFind.h"
#include "StarPos.h"
#include "FilmCheck.h"
#include "MainView.h"
#include "Page.h"

// Access point credentials for the finder's own WiFi network. Override them in secrets.h
// (gitignored, see secrets.example.h). Never put home network credentials here.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef AP_SSID
#define AP_SSID "SolarFinder"
#endif
#ifndef AP_PASSWORD
#define AP_PASSWORD "solarfinder"
#endif
// The finder's WiFi channel. Channel 1 (the default) is often crowded by neighbours' routers, which made
// big transfers (the page, the live view) crawl on 2 Dec 2026. Override in secrets.h if 6 is busy where you are.
// The finder's name (8 Dec 2026): http://sft.local on any network it's on (mDNS: the ASIAIR's hotspot, home
// WiFi, its own). On its own WiFi a small DNS server also answers the name, for phones without mDNS.
// Captive portal until the first-time setup is done (no target saved), as the dew controller does it: the DNS
// server answers every name with the finder, and unknown addresses (the phones' "am I online?" checks: Apple's
// hotspot-detect, Android's generate_204, Windows' connecttest) go to the page, so joining the SolarFinder
// WiFi opens the setup page by itself. Once set up, only the name is answered and nothing pops up.
// Off since 8 Dec 2026: the setup window was slow or didn't show on the owner's iPhone, and its keyboard got in
// the way, so the setup is at http://sft.local in the phone's browser. Set CAPTIVE_PORTAL 1 to bring it back.
#ifndef CAPTIVE_PORTAL
#define CAPTIVE_PORTAL 0
#endif
#ifndef HOST_NAME
#define HOST_NAME "sft"
#endif
DNSServer apDns;
static int dnsCaptive = -1;  // -1 not started, 0 the name only, 1 every name (captive portal)
static void dnsUpdate() {
  const int want = CAPTIVE_PORTAL && !targetSet() ? 1 : 0;
  if (want == dnsCaptive || dnsCaptive == -2) return;  // -2: the finder's own WiFi is off (Mount.ino)
  if (dnsCaptive >= 0) apDns.stop();
  apDns.setErrorReplyCode(want ? DNSReplyCode::NoError : DNSReplyCode::NonExistentDomain);
  apDns.start(53, want ? "*" : HOST_NAME ".local", WiFi.softAPIP());
  dnsCaptive = want;
}
// DHCP option 114 (RFC 8910, 8 Dec 2026): tells a joining phone the setup page's address straight away, so the
// setup window opens without waiting for its "am I online?" check (iPhones were slow to show it). Only during
// first-time setup; it goes at the next power-up once the target is saved.
#if __has_include("esp_netif.h")
#include "esp_netif.h"
static void apCaptiveUri() {
  static char uri[32];
  snprintf(uri, sizeof(uri), "http://%s/", WiFi.softAPIP().toString().c_str());
  esp_netif_t* n = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!n) return;
  esp_netif_dhcps_stop(n);
  esp_netif_dhcps_option(n, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, uri, strlen(uri));
  esp_netif_dhcps_start(n);
}
#else
static void apCaptiveUri() {}
#endif
#ifndef AP_CHANNEL
#define AP_CHANNEL 6
#endif

St4 st4;
QuickServer server(80);
Preferences prefs;

Settings cfg;
Calibration cal;
// Alt-az mounts (PC mode): the parallactic angle (deg) the calibration's vectors are turned for, or NAN (an
// equatorial mount, or a calibration made before this was kept). Mount.ino turns the vectors as the field rotates.
float calQ = NAN;
PcConfig pc;  // PC mode settings (Mount.ino)

// Camera / frame
bool camOk = false;
bool st4Ok = false;
char camError[96] = "";
camera_fb_t* heldFb = nullptr; // one-buffer mode: last analysed frame, kept for /snap.jpg until the next capture
int frameIdx = 0, frameW = 320, frameH = 240;  // frame size (FRAME_OPTIONS in Config.h; set in Camera.ino)
uint32_t frameSeq = 0;
SunResult lastSun;
constexpr float HOT_C = 75;               // chip temperature warning (tempUpdate)
static bool shootTestOn = false;  // cmd=shoottest running
// Camera rate (12 Dec 2026, heat): frames on demand (camRelaxUpdate in Mount.ino); a fresh-frame request (camHurry)
// gets one at once, the live view (camViewMs) one a second.
volatile bool camRelax = false, camHurry = false;
volatile uint32_t camViewMs = 0;
int8_t heatCam = -1, heatPs = -1;  // bench heat tests over USB ("heat cam|ps auto|on|off"): -1 automatic, 0 off, 1 on
static float chipC = NAN, chipMax = NAN;  // chip temperature now and the session's highest (S3 only)
int lastSharpness = 0;  // focus aid: steepest edges in the frame (higher = sharper)
uint32_t lastPreviewMs = 0;

// Finder state
Mode mode = Mode::IDLE;
Phase phase = Phase::MEASURE;
uint32_t waitUntil = 0;
bool startAfterCal = false;
int centredCount = 0;
uint32_t holdSinceMs = 0;    // when this run first reached HOLDING (0: not yet)
float holdMaxErrPx = 0;      // worst error measured since then
uint32_t findPressedMs = 0;  // last Start from the page: an ASIAIR found at a new address carries on with it (Scan.ino)
uint32_t lostSince = 0;
// Something in front of the Sun while holding (SunDetect.h: covered). Too little of its edge to steer by: wait, however
// it comes and goes, for up to COVER_MAX_MS. The mount keeps tracking meanwhile, so the Sun stays where it was.
uint32_t coverSince = 0, coverClearMs = 0;
constexpr uint32_t COVER_MAX_MS = 20 * 60000;
bool coverWaiting() { return mode == Mode::CENTRING && coverSince && (!lastSun.found || (lastSun.covered && !lastSun.sure)); }

// ---- The page keeps answering while the finder waits for the mount (22 Dec 2026: frozen for seconds at a time) ----
// Waiting for the ASIAIR's replies calls webServe(), and connecting to it runs beside the loop (runAside). What the page
// asks for meanwhile: pictures and status at once; Find, Stop and Calibrate are noted and done as soon as the wait is
// over (Stop also cuts it short); anything else is told to try again (503: the page does, by itself).
static int webDepth = 0;             // 1: the loop is serving; 2: serving from inside a wait
static volatile bool stopAsked = false;
static char webTodo[4][10];          // commands noted, in order
static SkyBody webTodoBody[4];
static int webTodoN = 0;
static char webDoing[10] = "";       // the one being done, for the page
bool webNested() { return webDepth > 1; }
void webServe() {
  if (webDepth) return;              // called from a handler: it isn't re-entrant
  webDepth = 2;
  apDns.processNextRequest();
  server.handleClient();
  webDepth = 0;
}
void webDelay(uint32_t ms) { const uint32_t t0 = millis(); do { webServe(); delay(2); } while (millis() - t0 < ms && !stopAsked); }
// Runs something slow (a connection being made, a search on the network) in its own task while the page is served.
// It must not touch anything a page handler uses, nor write to the log.
static bool runAside(const std::function<bool()>& f) {
#ifndef SFT_SIM
  struct Job { const std::function<bool()>* f; volatile bool ok, done; } j{&f, false, false};
  if (!webDepth && xTaskCreatePinnedToCore([](void* p) {
        Job* q = (Job*)p;
        q->ok = (*q->f)();
        __sync_synchronize();
        q->done = true;
        vTaskDelete(nullptr);
      }, "netjob", 8192, &j, 1, nullptr, 1) == pdPASS) {
    while (!j.done) { webServe(); delay(2); }
    __sync_synchronize();
    return j.ok;
  }
#endif
  return f();
}
static void webNote(const char* c, SkyBody b) {
  if (webTodoN >= 4) return;
  strlcpy(webTodo[webTodoN], c, sizeof(webTodo[0]));
  webTodoBody[webTodoN++] = b;
}
float lastErrPx = 0;
float slewErrBefore = -1;  // PC mode: the error before a centring slew, to check the slew went the right way

// Jump check: where the sun was at the last measurement, plus how far our own pulses since then
// should have moved it. A measurement far from that means something else moved the mount.
struct JumpCheck {
  bool valid = false;
  float x = 0, y = 0, px = 0, py = 0;
} jc;

// Wrong-way check: our corrections' expected moves and the Sun's actual moves, added up since
// centring started (or was last found fine). After a meridian flip, say, the old calibration pushes
// the Sun the wrong way a little each step: too slowly for the jump check to notice.
struct DriftCheck { float ex = 0, ey = 0, ax = 0, ay = 0; int k = 0; } dc;
constexpr float WRONGWAY_MIN_PX = 3.0f;    // judge once the corrections should have moved it this far
constexpr float WRONGWAY_RATIO = 0.3f;     // moved less than this share of the way we pushed: wrong
constexpr float WRONGWAY_SIGMAS = 3.5f;    // ...once the push is this many times the jitter it carries

// WAITING: watching for the sun to appear and then hold still before taking over.
struct Watch {
  uint32_t since = 0;        // waiting started (or the sun was last seen)
  bool seen = false;
  float ax = 0, ay = 0;      // where the sun has stayed since stillSince
  uint32_t stillSince = 0;
  uint32_t lastFrame = 0;
} wt;

// Calibration run
struct CalRun {
  int leg = 0;                // 0 RA+, 1 RA-, 2 DEC+, 3 DEC-
  float startX = 0, startY = 0;
  uint32_t cumMs = 0;
  float lastProj = 0;
  int n = 0;
  float noise2 = 0; int noiseN = 0;  // jitter from each leg's fit
  float t[CAL_MAX_SAMPLES], x[CAL_MAX_SAMPLES], y[CAL_MAX_SAMPLES];  // pulsed s; position from the leg's start
  float plusUx[2] = {0, 0}, plusUy[2] = {0, 0}, plusRate[2] = {0, 0}, minusRate[2] = {0, 0};
} cr;

// Set target: optional hands-off countdown, then the sun's position is averaged over a few frames.
struct TargetCapture {
  bool active = false;
  uint32_t collectAt = 0;   // countdown ends
  uint32_t lastFrame = 0;
  uint32_t lastGrabMs = 0;
  double sx = 0, sy = 0;
  float minX = 0, maxX = 0, minY = 0, maxY = 0;
  int n = 0;
} tc;
constexpr uint32_t TARGET_AVG_MS = 2000;
constexpr int TARGET_MIN_FRAMES = 5;
constexpr float TARGET_MAX_SPREAD_PX = 1.5f;

// ---------------- Log ----------------
constexpr int LOG_LINES = 30;
String logBuf[LOG_LINES];
uint32_t logSeq = 0;
uint32_t lastLogMs = 0;
bool serialOn = true;  // false while the OLED is using the serial pins

void logMsg(const char* fmt, ...) {
  char b[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  char line[208];
  const uint32_t s = millis() / 1000;
  snprintf(line, sizeof(line), "%02lu:%02lu:%02lu %s", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60),
           (unsigned long)(s % 60), b);
  if (serialOn) Serial.println(line);
  logBuf[logSeq % LOG_LINES] = line;
  logSeq++;
  lastLogMs = millis();
}

// ---------------- Optics helpers ----------------
float sensorWidthMm = SENSOR_WIDTH_MM;  // set from the sensor found (initCamera)
const char* sensorName = "?";
float arcsecPerPx() { return 206265.0f * (sensorWidthMm / frameW) / cfg.focalMm; }
// ---------------- What the finder looks for ----------------
// The Sun, always, unless a night mode was asked for with the start ("/cmd?do=start&body=moon", not on the page
// yet: whether the night modes sit behind a setting is decided once they are tested). Back to the Sun on every
// stop, so the Sun mode is exactly as before. Night moves: off unless turned on ("/set?nightmoves=1").
volatile SkyBody findBody = SkyBody::SUN;
SkyBody nextBody = SkyBody::SUN;  // asked for with the next start; used once
SkyBody askedBody = SkyBody::SUN;  // the last one asked for: a Find carried on after finding the ASIAIR again keeps to it
// The finder was last used on the Moon or a planet, so both solar filters may still be off. Saved, so it lasts over a
// power cut: nothing starts for the Sun (page, case button, Start by itself) until the page confirms they're back on.
bool filtersOff = false;
void loadFiltersOff() { prefs.begin("solarfinder", true); filtersOff = prefs.getBool("filtoff", false); prefs.end(); }
void setFiltersOff(bool off) {
  if (off == filtersOff) return;
  filtersOff = off;
  prefs.begin("solarfinder", false); prefs.putBool("filtoff", off); prefs.end();
  if (!off) logMsg("Solar filters confirmed back on.");
}
double findBodyDiamAs = 0;        // the Moon's size now (arcsec)
bool nightMoves = false;
// Planets wait for the night camera test: refused while this is false (the release). The
// simulator sets it for each planet scenario.
bool planetsReady = NIGHT_TEST;
// The known stars round the planet, as pixel offsets from it (Mount.ino planetStarsUpdate, from the calibration).
constexpr int PLANET_STARS_MAX = 24;
float planetStarOff[2 * PLANET_STARS_MAX];
volatile int planetStarsN = 0;
bool isPlanet(SkyBody b) { return b != SkyBody::SUN && b != SkyBody::MOON; }
// The film check (FilmCheck.h): off by default until its level is set from the bright-cloud test.
bool filmCheck = FILM_CHECK_DEFAULT;
void loadFilmCheck() { prefs.begin("solarfinder", true); filmCheck = prefs.getBool("filmcheck", FILM_CHECK_DEFAULT); prefs.end(); }
void setFilmCheck(bool on) {
  if (on == filmCheck) return;
  filmCheck = on;
  prefs.begin("solarfinder", false); prefs.putBool("filmcheck", filmCheck); prefs.end();
  logMsg(filmCheck ? "Film check on: the finder won't look for the Sun by day with a bright sky (film off)." : "Film check off.");
}
// The texts during a run: "sun" / "Sun" in a Sun run, exactly as before; the body's name in a night run.
const char* bodyLc() { return findBody == SkyBody::SUN ? "sun" : skyBodyName(findBody); }
const char* bodyUc() { return skyBodyName(findBody); }
// With "the" where English needs it: "the sun" / "The sun" (Sun runs, as before), "the Moon", "Mars".
const char* bodyThe() { return findBody == SkyBody::SUN ? "the sun" : findBody == SkyBody::MOON ? "the Moon" : skyBodyName(findBody); }
const char* bodyTheUc() { return findBody == SkyBody::SUN ? "The sun" : findBody == SkyBody::MOON ? "The Moon" : skyBodyName(findBody); }
void stopFinder(const char* why);
void stopFinderf(const char* fmt, ...) {
  char b[200];
  va_list a;
  va_start(a, fmt);
  vsnprintf(b, sizeof(b), fmt, a);
  va_end(a);
  stopFinder(b);
}
float expectedDiamPx() {
  if (findBody == SkyBody::MOON && findBodyDiamAs > 0) return findBodyDiamAs / arcsecPerPx();
  if (isPlanet(findBody)) return 3.0f;  // a point
  return cfg.focalMm * SUN_DIAMETER_RAD / (sensorWidthMm / frameW);
}

void loadNightMoves() { prefs.begin("solarfinder", true); nightMoves = prefs.getBool("nightmoves", false); prefs.end(); }
void setNightMoves(bool on) {
  if (on == nightMoves) return;
  nightMoves = on;
  prefs.begin("solarfinder", false); prefs.putBool("nightmoves", nightMoves); prefs.end();
  logMsg(nightMoves ? "Night moves on: the finder may move the mount to the Moon or a planet (solar film off)." : "Night moves off.");
}
// The frame's analysis for what is looked for: the Sun's detector, or the Moon's limb fit (same result type).
// A planet: the points in the frame (PointFind.cpp), and of those the one the known stars say is the planet
// (pickByStars), or the brightest before there is a calibration to place the stars with.
SunResult detectPlanet(const uint8_t* img, int w, int h) {
  const PointFindResult pf = findPoint(img, w, h, w / 2.0f, h / 2.0f, max(w, h) / 2);
  SunResult r;
  r.bg = (uint8_t)constrain((int)lroundf(pf.bg), 0, 255);
  if (!pf.nPoints) { r.reason = pf.reason[0] ? pf.reason : "no point in view"; r.peak = r.bg; return r; }
  const int n = planetStarsN;
  const int i = n > 0 ? pickByStars(pf, planetStarOff, n, w, h) : 0;
  const PointSource& p = pf.points[i < 0 ? 0 : i];
  r.found = true;
  r.x = p.x; r.y = p.y;
  r.diamPx = 2;
  r.area = p.area;
  r.peak = (uint8_t)constrain((int)lroundf(pf.bg + p.peak), 0, 255);
  r.thr = (uint8_t)constrain((int)lroundf(pf.bg + 5 * pf.noise), 0, 255);
  return r;
}
SunResult detectFrame(const uint8_t* img, int w, int h) {
  if (isPlanet(findBody)) return detectPlanet(img, w, h);
  if (findBody != SkyBody::MOON) return detectSun(img, w, h, expectedDiamPx());
  const MoonLimbResult m = fitMoonLimb(img, w, h, expectedDiamPx());
  SunResult r;
  r.found = m.found;
  r.x = m.x; r.y = m.y;
  r.diamPx = 2 * m.r;
  r.area = (int)(M_PI * m.r * m.r);
  r.bg = m.bg; r.peak = m.peak; r.thr = (uint8_t)((m.bg + m.peak) / 2);
  r.reason = m.reason;
  return r;
}
// The main camera check (MainCam.ino) moves the target while it searches, centres or frames.
float targetX() { return mcSteering() ? mcTargetX() : cfg.targetX >= 0 ? cfg.targetX : (frameW - 1) / 2.0f; }
float targetY() { return mcSteering() ? mcTargetY() : cfg.targetY >= 0 ? cfg.targetY : (frameH - 1) / 2.0f; }
// First-time setup: the target (where the sun sits in the finder when it is centred in the main
// camera) must be set before the finder will run. Until then the target shows at the frame centre.
bool targetSet() { return cfg.targetX >= 0 && cfg.targetY >= 0; }

// Brightness check, shown live in the first-time setup and as a warning at any time.
//   ok: disk found, brightest part 170-249 (bright but not saturated)
//   dim / bright: auto exposure is still adjusting (or set exposure by hand if it's off)
//   nofilter: still saturated at the shortest exposure and no gain. Nearly always means the
//             solar film is missing or damaged.
// White all over at the shortest exposure, but a disc of about the right size on a dark sky: the film is on, only a
// little bright for this lens (real Sun through eclipse film, 22 Dec 2026: 36 to 42 px for 34, sky 3 to 5). Its centre
// is still good. Without the film the glare is far bigger and the sky isn't dark.
static bool whiteDiscOk() {
  return lastSun.found && lastSun.bg < 40 && lastSun.diamPx < 1.3f * expectedDiamPx();
}

const char* exposureState() {
  if (lastSun.peak >= 250 && cfg.aec <= 2 && cfg.gain == 0) return whiteDiscOk() ? "ok" : "nofilter";
  if (lastSun.peak >= 250) return "bright";
  if (!lastSun.found) return "nosun";
  if (lastSun.peak < 170) return "dim";
  return "ok";
}

// Whether the current view is good enough to set the target from. why is set when it isn't.
bool canSetTarget(const char** why) {
  if (!camOk) { *why = "camera not working"; return false; }
  if (!lastSun.found) { *why = "no sun in view"; return false; }
  if (lastSun.partial) { *why = "sun is at the edge of the frame"; return false; }
  if (lastSun.covered) { *why = SUN_COVERED; return false; }
  if (lastSun.peak >= 250 && strcmp(exposureState(), "ok")) { *why = "sun overexposed: wait for the exposure to settle"; return false; }
  return true;
}

// ---------------- Persistence ----------------
void loadPrefs() {
  prefs.begin("solarfinder", true);
  Settings s;
  if (prefs.getBytes("cfg", &s, sizeof(s)) == sizeof(s) && s.version == SETTINGS_VERSION) cfg = s;
  Calibration c;
  if (prefs.getBytes("cal", &c, sizeof(c)) == sizeof(c) && c.version == CALIB_VERSION) cal = c;
  calQ = prefs.getFloat("calq", NAN);
  prefs.end();
}
bool nightExpOn = false;             // the Moon's or a planet's own exposure is in use (Camera.ino)
int dayAec = 100, dayGain = 0;       // the Sun's, kept for when it ends
void saveSettings() {
  Settings c = cfg;
  if (nightExposing()) { c.aec = dayAec; c.gain = dayGain; }  // the Moon's exposure isn't the Sun's
  prefs.begin("solarfinder", false); prefs.putBytes("cfg", &c, sizeof(c)); prefs.end();
}
void saveCalibration() {
  prefs.begin("solarfinder", false);
  prefs.putBytes("cal", &cal, sizeof(cal));
  prefs.putFloat("calq", calQ);
  prefs.end();
}

// Camera: Camera.ino

// ---------------- Finder control ----------------
// Why the finder last stopped by itself (not from a button), for the page until the next Start.
char lastStopWhy[160] = "";

void stopFinder(const char* why) {
  if (strncmp(why, "Stopped", 7) && strncmp(why, "Firmware", 8)) strlcpy(lastStopWhy, why, sizeof(lastStopWhy));
  else lastStopWhy[0] = 0;
  if (!strncmp(why, "Stopped", 7)) followClear();  // stopped on purpose: no longer following the Sun
  st4.stop();
  if (!strncmp(why, "Stopped", 7)) pcTrackRestore();  // the mount's tracking rate back from Solar (it stays Solar on errors, to keep the Sun)
  pcStop();
  const bool nightRun = findBody != SkyBody::SUN && mode != Mode::IDLE;
  findBody = SkyBody::SUN;  // the next look is for the Sun again
  findBodyDiamAs = 0;
  nightExposureEnd();
  mode = Mode::IDLE;
  phase = Phase::MEASURE;
  startAfterCal = false;
  logMsg("%s", why);
  if (nightRun) logMsg("%s", FILM_BACK_ON);
  // Something went wrong (not a stop from a button, or a normal finish): sound it on the case.
  if (strstr(why, "fail") || strstr(why, "lost") || strstr(why, "refused") || strstr(why, "unusable")) alertError();
}

void waitMs(uint32_t ms) { phase = Phase::WAIT; waitUntil = millis() + ms; }

// ---------------- Moving the mount: ST-4 relays, or Alpaca in PC mode ----------------
// RA only: for trackers and mounts with no DEC drive (or no DEC on the guide port). Calibration does
// RA+ and RA- only, and centring moves the Sun along the RA direction only; whatever is left across
// it is DEC, set by hand. ST-4 mode only (PC mode drives both axes). Saved apart from Settings.
bool raOnly = false;
bool raOnlyActive() { return raOnly && !pcMode(); }
void loadRaOnly() { prefs.begin("solarfinder", true); raOnly = prefs.getBool("raonly", false); prefs.end(); }
void setRaOnly(bool v) {
  if (v == raOnly) return;
  raOnly = v;
  prefs.begin("solarfinder", false); prefs.putBool("raonly", raOnly); prefs.end();
  logMsg(raOnly ? "RA only: DEC isn't used. Set DEC by hand so the Sun crosses the target."
                : "RA and DEC both used.%s", !raOnly && cal.valid && cal.decX == 0 && cal.decY == 0
                                              ? " The saved calibration is RA only: calibrate again." : "");
}
// Imaging or visual: how the first-time check is done. Imaging with an ASIAIR reads the main camera's
// subs; visual asks whether the Sun is in the eyepiece, then the user centres it with the arrows and
// presses Done. Saved apart from Settings.
bool visualUse = false;
// Start by itself (Mount.ino): opt-in, saved; autoDone: started since the mount was last reachable.
bool autoStart = false;
bool autoDone = false;
bool autoSkip = false;  // Stop pressed while it waited: no start by itself until a restart or a Find
bool safetySeen = false;  // the page's solar safety notice was confirmed since power-up (shown again after each restart)
bool useSet = false;      // imaging or visual has been chosen on the page (asked once, after the safety notice)
void loadVisual() { prefs.begin("solarfinder", true); visualUse = prefs.getBool("visual", false); useSet = prefs.getBool("useset", false); prefs.end(); }
void setVisual(bool v) {
  if (!useSet) { useSet = true; prefs.begin("solarfinder", false); prefs.putBool("useset", true); prefs.end(); }
  if (v == visualUse) return;
  visualUse = v;
  prefs.begin("solarfinder", false); prefs.putBool("visual", visualUse); prefs.end();
  logMsg(visualUse ? "Using the scope visually: the check asks about the eyepiece." : "Using the scope for imaging.");
}
// DEC backlash: after DEC reverses, the gears take this long (at guide rate) to engage before the
// mount moves. Measured on calibration's DEC- leg (the one reversal it always makes), editable on the
// page (0 = off), and added to a DEC pulse that goes the other way from the last one. ST-4 mode only.
// Saved apart from the calibration so a saved calibration from older firmware still loads.
uint32_t decBacklashMs = 0;
int8_t decLastDir = 0;  // +1 DEC+, -1 DEC-, 0 unknown
constexpr uint32_t DEC_BACKLASH_MAX_MS = 30000;
// Frame-to-frame jitter of the Sun's centre (px, 1 sigma per axis), measured by the last calibration
// (seeing and camera noise). The wrong-way check waits for pushes well above it.
float calNoisePx = 0.15f;
void loadDecBacklash() {
  prefs.begin("solarfinder", true);
  decBacklashMs = prefs.getUInt("decbl", 0);
  calNoisePx = prefs.getFloat("calnoise", 0.15f);
  prefs.end();
}
void setDecBacklash(uint32_t ms) {
  decBacklashMs = min(ms, DEC_BACKLASH_MAX_MS);
  prefs.begin("solarfinder", false); prefs.putUInt("decbl", decBacklashMs); prefs.end();
}

// An RA-only calibration (DEC vector zero) can't be used to drive both axes.
static bool calHasDec() { return cal.decX != 0 || cal.decY != 0; }
bool calHalf = false;  // PC and ASIAIR mode: the test slews are measured, the moves not yet
bool calUsable() {
  if (pcMode() && calHalf) return false;
  if (pcMode() && pcAltaz() && isnan(calQ)) return false;  // alt-az: only a calibration that knows its field angle
  return cal.valid && cal.frameW == frameW && cal.drive == pc.drive && (raOnlyActive() || pcMode() || calHasDec());
}

// A guide pulse. False (and logged) if it was refused.
bool drivePulse(St4::Dir d, uint32_t ms) {
  if (pcMode()) {
    if (pcPulse(d, ms)) return true;
    logMsg("PC mode %s pulse failed: %s", St4::dirName(d), pcError());
    return false;
  }
  const St4::Result r = st4.pulse(d, ms);
  if (r == St4::OK) return true;
  logMsg("ST-4 %s pulse refused: %s", St4::dirName(d), St4::resultName(r));
  return false;
}
bool driveBusy() { return pcMode() ? pcBusy() : st4.isPulsing(); }

void jumpReset() { jc.valid = false; }
void jumpAnchor(const SunResult& s) { jc.valid = s.found; jc.x = s.x; jc.y = s.y; jc.px = jc.py = 0; }
// How far the sun is from where it should be (0 if there's nothing to compare with).
float jumpPx(const SunResult& s) {
  if (!jc.valid || !s.found) return 0;
  const float dx = s.x - (jc.x + jc.px), dy = s.y - (jc.y + jc.py);
  return sqrtf(dx * dx + dy * dy);
}

// Wait for the sun to appear and hold still (ST-4 mode, and after a jump).
void beginWaiting() {
  st4.stop();
  pcStop();
  wt = Watch();
  wt.since = millis();
  wt.lastFrame = frameSeq;
  mode = Mode::WAITING;
  phase = Phase::MEASURE;
  jumpReset();
  decLastDir = 0;  // the mount may have been moved: which way DEC last went is unknown
}

// The sun has been still for STILL_MS: carry on with whatever is needed.
static void takeOver() {
  logMsg("Sun still: taking over.");
  if (!calUsable()) beginCalibration(true);
  else beginCentring();
}

void waitStep() {
  const uint32_t now = millis();
  if (now - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);
  if (frameSeq == wt.lastFrame) return;
  wt.lastFrame = frameSeq;
  if (!lastSun.found) {
    if (wt.seen) { wt.seen = false; wt.since = now; logMsg("Sun out of view again: waiting."); }
    if (now - wt.since > WAIT_TIMEOUT_MS) stopFinder("No sun for 10 minutes. Stopped.");
    return;
  }
  if (!wt.seen) {
    wt.seen = true;
    wt.ax = lastSun.x; wt.ay = lastSun.y; wt.stillSince = now;
    logMsg("Sun found: stop the GoTo. Taking over once it's still.");
    return;
  }
  const float dx = lastSun.x - wt.ax, dy = lastSun.y - wt.ay;
  if (dx * dx + dy * dy > STILL_PX * STILL_PX) { wt.ax = lastSun.x; wt.ay = lastSun.y; wt.stillSince = now; return; }
  if (now - wt.stillSince >= STILL_MS) takeOver();
}
// Seconds the sun has been still while waiting (-1 if not seen).
float waitStillS() { return mode == Mode::WAITING && wt.seen ? (millis() - wt.stillSince) / 1000.0f : -1; }
bool waitSeen() { return mode == Mode::WAITING && wt.seen; }

void beginCentring() {
  mode = Mode::CENTRING;
  slewErrBefore = -1;
  phase = Phase::MEASURE;
  centredCount = 0;
  holdSinceMs = 0;
  holdMaxErrPx = 0;
  lostSince = coverSince = coverClearMs = 0;
  jumpReset();
  dc = DriftCheck();
  logMsg("Centring on target (%.1f, %.1f)", targetX(), targetY());
}

void beginCalibration(bool thenCentre) {
  if (pcMode()) { pcBeginCal(thenCentre); return; }
  if (!lastSun.found) { logMsg("Can't calibrate: no sun in view (%s)", lastSun.reason); return; }
  cr = CalRun();
  startAfterCal = thenCentre;
  mode = Mode::CALIBRATING;
  phase = Phase::MEASURE;
  cr.leg = -1;  // first measurement sets the start of leg 0
  cr.noise2 = 0; cr.noiseN = 0;
  jumpReset();
  logMsg("Calibrating%s: each direction moves the sun %.1f px. This takes a few minutes at guide rate.",
         raOnlyActive() ? " RA only" : "", cfg.calTargetPx);
}

static St4::Dir legDir(int leg) {
  static const St4::Dir d[4] = {St4::RA_PLUS, St4::RA_MINUS, St4::DEC_PLUS, St4::DEC_MINUS};
  return d[leg];
}

void calPulse() {
  St4::Result r = st4.pulse(legDir(cr.leg), cfg.calChunkMs);
  if (r != St4::OK) {
    stopFinder("Calibration stopped: ST-4 pulse refused");
    logMsg("  %s: %s", St4::dirName(legDir(cr.leg)), St4::resultName(r));
    return;
  }
  cr.cumMs += cfg.calChunkMs;
  phase = Phase::WAIT_PULSE;
}

void calStartLeg(int leg, const SunResult& s) {
  cr.leg = leg;
  cr.startX = s.x;
  cr.startY = s.y;
  cr.cumMs = 0;
  cr.n = 0;
  cr.lastProj = 0;
  calPulse();
}

// Fits the leg's samples to "still for t0 seconds, then moving at a steady speed" (x and y each a
// straight line from the knee at t0), with an offset for the noise in the start position. Fitting x
// and y rather than the distance moved keeps seeing jitter from making the axis look slow, and the
// knee is the dead time (backlash) at the start of a leg.
LegFit calFitLeg() {
  LegFit best;
  const int n = cr.n;
  if (n < 3) return best;
  const float tEnd = cr.t[n - 1];
  float bestScore = -1, noKneeScore = -1;
  LegFit noKnee;
  constexpr float KNEE_MIN_GAIN = 12;  // in jitter variances: about 3.5 sigma
  for (float t0 = 0; t0 <= tEnd; t0 += 0.25f) {
    // Sample 0 is the start itself (t 0, position 0, 0).
    float sh = 0, shh = 0, sx = 0, sy = 0, shx = 0, shy = 0, sxx = 0, syy = 0;
    int moving = 0;
    for (int i = -1; i < n; i++) {
      const float t = i < 0 ? 0 : cr.t[i], px = i < 0 ? 0 : cr.x[i], py = i < 0 ? 0 : cr.y[i];
      const float h = t > t0 ? t - t0 : 0;
      if (h > 0) moving++;
      sh += h; shh += h * h; sx += px; sy += py; shx += h * px; shy += h * py; sxx += px * px; syy += py * py;
    }
    if (moving < 2) break;
    const float m = n + 1;
    const float vh = shh - sh * sh / m;
    if (vh <= 1e-6f) continue;
    const float cx = shx - sh * sx / m, cy = shy - sh * sy / m;
    const float score = (cx * cx + cy * cy) / vh;  // the fit's explained variance: higher is better
    const LegFit f{t0, cx / vh, cy / vh, 0, true};
    if (t0 == 0) { noKnee = f; noKneeScore = score; }
    if (score > bestScore) {
      bestScore = score; best = f;
      // What the line doesn't explain is the jitter: per axis, over m samples less 3 fitted numbers.
      const float res = (sxx - sx * sx / m) + (syy - sy * sy / m) - score;
      best.noise = m > 3 ? sqrtf(max(0.0f, res) / (2 * (m - 3))) : 0;
    }
  }
  // A knee (dead time) only when it fits clearly better than a straight line from the start: in bad
  // seeing a short leg can look like it paused at first. The bar allows for trying many knees.
  if (best.ok && best.t0 > 0 && noKnee.ok && bestScore - noKneeScore < KNEE_MIN_GAIN * best.noise * best.noise) {
    const float noise = best.noise;
    best = noKnee;
    best.noise = noise;
  }
  return best;
}

void calFinish() {
  if (cr.noiseN) {
    calNoisePx = sqrtf(cr.noise2 / cr.noiseN);
    prefs.begin("solarfinder", false); prefs.putFloat("calnoise", calNoisePx); prefs.end();
    logMsg("%s's centre jitters %.2f px from frame to frame (seeing).", bodyUc(), calNoisePx);
  }
  cal.version = CALIB_VERSION;
  calQ = NAN;  // ST-4: an equatorial mount
  cal.frameW = frameW;
  cal.raX = cr.plusUx[0] * cr.plusRate[0];
  cal.raY = cr.plusUy[0] * cr.plusRate[0];
  cal.decX = cr.plusUx[1] * cr.plusRate[1];
  cal.decY = cr.plusUy[1] * cr.plusRate[1];
  cal.raMinusRate = cr.minusRate[0];
  cal.decMinusRate = cr.minusRate[1];
  cal.drive = (uint8_t)Drive::ST4;
  cal.pier = -1;
  const float k = arcsecPerPx() / SIDEREAL_ARCSEC_PER_S;
  if (raOnlyActive()) {
    cal.decX = cal.decY = 0;
    cal.decMinusRate = 0;
    logMsg("Calibration (RA only): RA+ %.2fx, RA- %.2fx sidereal.", cr.plusRate[0] * k, cr.minusRate[0] * k);
    cal.valid = true;
    saveCalibration();
    if (startAfterCal) beginCentring();
    else stopFinder("Calibration saved.");
    return;
  }

  const float cosA = cr.plusUx[0] * cr.plusUx[1] + cr.plusUy[0] * cr.plusUy[1];
  const float angle = acosf(constrain(fabsf(cosA), 0.0f, 1.0f)) * 180.0f / (float)M_PI;
  logMsg("Calibration: RA+ %.2fx, RA- %.2fx, DEC+ %.2fx, DEC- %.2fx sidereal. Axes %.0f deg apart (expect ~90).",
       cr.plusRate[0] * k, cr.minusRate[0] * k, cr.plusRate[1] * k, cr.minusRate[1] * k, angle);
  if (angle < 30) {
    cal.valid = false;
    stopFinder("Calibration failed: RA and DEC moved the sun the same way. Check the ST-4 wiring.");
    return;
  }
  if (angle < 60) logMsg("Warning: axes far from perpendicular; centring may be slow. Try recalibrating.");
  cal.valid = true;
  saveCalibration();
  if (startAfterCal) beginCentring();
  else stopFinder("Calibration saved.");
}

void calStep(const SunResult& s) {
  if (!s.found) { stopFinderf("Calibration stopped: %s lost", bodyLc()); logMsg("  (%s)", s.reason); return; }
  const float jump = jumpPx(s);
  if (jump > JUMP_PX) {
    logMsg("%s jumped %.0f px: the mount was moved. Waiting until it's still, then calibrating again.", bodyUc(), jump);
    beginWaiting();
    return;
  }
  jumpAnchor(s);  // calibration pulses move it well under a pixel per step
  if (cr.leg < 0) { calStartLeg(0, s); return; }

  const int axis = cr.leg / 2;
  const bool plus = (cr.leg % 2) == 0;
  const float dx = s.x - cr.startX, dy = s.y - cr.startY;
  const float proj = plus ? sqrtf(dx * dx + dy * dy) : -(dx * cr.plusUx[axis] + dy * cr.plusUy[axis]);
  if (cr.n < CAL_MAX_SAMPLES) { cr.t[cr.n] = cr.cumMs / 1000.0f; cr.x[cr.n] = dx; cr.y[cr.n] = dy; cr.n++; }
  cr.lastProj = proj;
  logMsg("Cal %s: %.0f s pulsed, moved %.2f px", St4::dirName(legDir(cr.leg)), cr.cumMs / 1000.0f, proj);

  if (proj >= cfg.calTargetPx) {
    LegFit f = calFitLeg();
    if (f.ok) { cr.noise2 += f.noise * f.noise; cr.noiseN++; }
    if (plus) {
      // Direction and speed from the fit; the last sample alone if the fit failed.
      float vx = f.vx, vy = f.vy;
      if (!f.ok || vx * dx + vy * dy <= 0) { vx = dx / cr.t[cr.n - 1]; vy = dy / cr.t[cr.n - 1]; }
      const float rate = sqrtf(vx * vx + vy * vy);
      cr.plusUx[axis] = vx / rate;
      cr.plusUy[axis] = vy / rate;
      cr.plusRate[axis] = rate;
    } else {
      // Speed along the minus direction (opposite to plus).
      float rate = -(f.vx * cr.plusUx[axis] + f.vy * cr.plusUy[axis]);
      if (!f.ok || rate <= 0) { rate = proj / cr.t[cr.n - 1]; f.t0 = 0; }
      cr.minusRate[axis] = rate;
      if (axis == 1) {
        const float dead = f.t0;
        setDecBacklash(dead < 0.5f ? 0 : (uint32_t)(dead * 1000));
        if (decBacklashMs) logMsg("DEC backlash: about %.1f s at guide rate. Added to DEC pulses after a reversal.", dead);
        else logMsg("DEC backlash: none measured.");
        decLastDir = -1;  // the DEC- leg was the last DEC move
      }
    }
    if (cr.leg == 3 || (cr.leg == 1 && raOnlyActive())) { calFinish(); return; }
    calStartLeg(cr.leg + 1, s);
    return;
  }
  if (cr.cumMs >= CAL_MAX_LEG_MS) {
    char b[140];
    snprintf(b, sizeof(b), "Calibration failed: %s moved the sun only %.2f px in %lu s. Check wiring and guide rate.",
             St4::dirName(legDir(cr.leg)), proj, (unsigned long)(cr.cumMs / 1000));
    stopFinder(b);
    return;
  }
  calPulse();
}

// Pulse length (ms) and direction for a signed amount of "+ pulse seconds" on one axis.
static uint32_t axisPulse(float plusSec, float plusRate, float minusRate, bool& minus) {
  minus = plusSec < 0;
  float sec = fabsf(plusSec);
  if (minus && minusRate > 0) sec *= plusRate / minusRate;
  float ms = sec * 1000.0f;
  if (ms > cfg.maxCorrMs) ms = cfg.maxCorrMs;
  return ms < MIN_PULSE_MS ? 0 : (uint32_t)ms;
}

// ASIAIR mode: one command with no answer is a blip on the WiFi (22 Dec 2026), not a reason to stop holding.
static uint8_t airMissed = 0;
static bool airMissRetry() {
  if (!airMode() || ++airMissed > 5) { airMissed = 0; return false; }
  logMsg("No answer from the ASIAIR (%u of 5): trying again.", airMissed);
  jumpReset();
  dc = DriftCheck();
  waitMs(2000);
  return true;
}

void centreStep(const SunResult& s) {
  const uint32_t now = millis();
  // The ASIAIR flipping or slewing the mount: keep off until it's done. Asked at once if the Sun vanished or jumped.
  if (pcMode() && airYield(s, (!s.found && !lostSince) || jumpPx(s) > JUMP_PX)) {
    lostSince = 0;
    centredCount = 0;
    jumpReset();
    if (mode == Mode::CENTRING && airYielding()) waitMs(500);
    return;
  }
  // Behind branches or a cloud's edge: its centre can't be told, so leave the mount alone until it can.
  if (s.covered && !s.sure) {
    if (!coverSince) { coverSince = max(1UL, (unsigned long)now); logMsg("Something is in front of the Sun (branches or cloud?): waiting for it to clear. The mount keeps tracking."); }
    coverClearMs = 0;
    lostSince = 0;
    centredCount = 0;
    slewErrBefore = -1;
    jumpReset();
    dc = DriftCheck();
    if (now - coverSince > COVER_MAX_MS) { stopFinder("Something has been in front of the Sun for 20 minutes. Stopped."); return; }
    waitMs(1000);
    return;
  }
  if (coverSince && s.found) {
    if (!coverClearMs) coverClearMs = max(1UL, (unsigned long)now);
    if (now - coverClearMs > 15000) { coverSince = 0; logMsg("The Sun is clear again: carrying on."); }
  }
  if (!s.found) {
    coverClearMs = 0;
    if (!lostSince) { lostSince = now; logMsg("%s not detected (%s). Waiting…", bodyUc(), s.reason); }
    if (coverSince) {  // behind something it was already passing: the same patience
      jumpReset();
      if (now - coverSince > COVER_MAX_MS) { stopFinder("Something has been in front of the Sun for 20 minutes. Stopped."); return; }
    } else if (now - lostSince > cfg.lostTimeoutMs) { stopFinderf("%s lost for too long. Stopped.", bodyUc()); return; }
    waitMs(1000);
    return;
  }
  if (lostSince) { logMsg("%s back in view.", bodyUc()); lostSince = 0; }

  const float jump = jumpPx(s);
  if (jump > JUMP_PX) {
    // Moved the opposite way to a big correction of ours: the calibration is wrong (an ST-4
    // calibration used after a meridian flip, say), not someone else moving the mount.
    const float mx = s.x - jc.x, my = s.y - jc.y, pl = sqrtf(jc.px * jc.px + jc.py * jc.py);
    if (pl > 2 && mx * jc.px + my * jc.py < 0) {
      logMsg("%s moved the wrong way: the calibration doesn't match (meridian flip?). Calibrating again.", bodyTheUc());
      st4.stop();
      beginCalibration(true);
      return;
    }
    logMsg("%s jumped %.0f px: the mount was moved. Waiting until it's still.", bodyUc(), jump);
    beginWaiting();
    return;
  }
  // Only steps where we pulsed (measured just after the pulse): between corrections the Sun drifts
  // with no push from us, and counting that would make holding against drift look like "wrong way".
  if (jc.valid && (jc.px != 0 || jc.py != 0)) {
    dc.ex += jc.px; dc.ey += jc.py;
    dc.ax += s.x - jc.x; dc.ay += s.y - jc.y; dc.k++;
    // Each step's measured move carries two frames' jitter, so k steps carry sqrt(2k) of it. Decide
    // only once the push is WRONGWAY_SIGMAS times that (and at least WRONGWAY_MIN_PX): in bad seeing
    // it takes more steps, but jitter alone can't look like a wrong way.
    const float e2 = dc.ex * dc.ex + dc.ey * dc.ey;
    const float noise = WRONGWAY_SIGMAS * calNoisePx;
    if (e2 >= WRONGWAY_MIN_PX * WRONGWAY_MIN_PX && e2 >= 2 * dc.k * noise * noise) {
      const float share = (dc.ax * dc.ex + dc.ay * dc.ey) / e2;  // 1 = moved as pushed, -1 = the opposite way
      dc = DriftCheck();
      if (share < WRONGWAY_RATIO && (!pcMode() || !pcHasPier() || airMode())) {  // PC mode with a side of pier: pcCheckPier()
        logMsg("%s moved the wrong way (%.0f%% of the way it was pushed): the calibration doesn't match "
               "(meridian flip?). Calibrating again.", bodyTheUc(), share * 100);
        st4.stop();
        beginCalibration(true);
        return;
      }
    }
  }
  jumpAnchor(s);
  if (pcMode() && (pcCheckPier() || pcCheckTracking())) return;
  if (pcMode()) pcFieldRotate();  // alt-az: turn the calibration with the field

  float ex = targetX() - s.x, ey = targetY() - s.y;
  lastErrPx = sqrtf(ex * ex + ey * ey);
  // After a centring slew: if the error grew, the calibration is the wrong way round (a meridian flip
  // with no side of pier to read, as in ASIAIR mode). The pulse check below never sees slews.
  if (slewErrBefore > 0) {
    const float before = slewErrBefore;
    slewErrBefore = -1;
    if (pcMode() && lastErrPx > before * 1.3f + 2.0f) {
      logMsg("%s moved the wrong way after a centring slew (%.0f px off, was %.0f): the calibration doesn't match "
             "(meridian flip?). Calibrating again.", bodyTheUc(), lastErrPx, before);
      beginCalibration(true);
      return;
    }
  }
  float centreErr = lastErrPx;
  if (raOnlyActive()) {
    // Only the part of the error along RA can be fixed; the rest is DEC, for the user to set by hand.
    const float raLen = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY);
    if (raLen < 1e-6f) { stopFinder("Calibration is unusable. Recalibrate."); cal.valid = false; return; }
    const float ux = cal.raX / raLen, uy = cal.raY / raLen;
    const float along = ex * ux + ey * uy, across = -ex * uy + ey * ux;
    static uint32_t decHintMs = 0;
    if (fabsf(across) > max(3.0f, 2 * cfg.deadzonePx) && now - decHintMs > 30000) {
      decHintMs = now;
      logMsg("RA only: the Sun is %.1f px (%.1f arcmin) off target in DEC. Adjust DEC by hand.",
             fabsf(across), fabsf(across) * arcsecPerPx() / 60);
    }
    ex = along * ux; ey = along * uy;
    centreErr = fabsf(along);
  }
  if (holdSinceMs) holdMaxErrPx = max(holdMaxErrPx, lastErrPx);
  if (centreErr <= cfg.deadzonePx) {
    centredCount++;
    if (centredCount == 2 && !holdSinceMs) { holdSinceMs = max(1UL, (unsigned long)now); holdMaxErrPx = lastErrPx; }
    if (centredCount == 2) logMsg("Centred: error %.2f px (%.0f arcsec).", lastErrPx, lastErrPx * arcsecPerPx());
    if (isPlanet(findBody) && centredCount >= 2) { planetCentred(); return; }  // planets aren't held (too small)
    if (!cfg.hold && centredCount >= 2) { stopFinder("Centred. Stopped (hold is off)."); return; }
    waitMs(cfg.guideEveryMs);
    return;
  }
  if (centredCount >= 2) logMsg("Drifted %.2f px, correcting.", centreErr);
  centredCount = 0;
  // PC mode: a slew for big errors, or whenever pulses would take long (EQMOD's default guide rate is 0.1x).
  const float rRate = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY), dRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
  const float slowRate = raOnlyActive() || dRate <= 0 ? rRate : min(rRate, dRate);  // px/s
  const bool slowPulses = slowRate > 0 && lastErrPx > PC_SLEW_MIN_PX && lastErrPx / slowRate > PC_SLEW_IF_PULSE_S;
  if (pcMode() && (lastErrPx > SLEW_CORR_PX || slowPulses) && cal.eX != 0) {
    if (pcHasPier() && pcCheckPierNow()) return;  // a flip shows in the side of pier: check before slewing
    if (pcCentreSlew(ex, ey)) { slewErrBefore = lastErrPx; phase = Phase::WAIT_PULSE; return; }
  }

  const float raRate = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY);
  const float decRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
  float a, b;
  if (raOnlyActive()) {
    // Seconds of RA+ that move the Sun the along-RA error.
    a = cfg.aggression * (ex * cal.raX + ey * cal.raY) / (raRate * raRate);
    b = 0;
  } else {
    // Solve [ra dec] * [a b]^T = error for seconds of "+" pulse on each axis.
    const float det = cal.raX * cal.decY - cal.decX * cal.raY;
    if (fabsf(det) < 1e-9f) { stopFinder("Calibration is unusable. Recalibrate."); cal.valid = false; return; }
    a = cfg.aggression * (ex * cal.decY - cal.decX * ey) / det;
    b = cfg.aggression * (cal.raX * ey - ex * cal.raY) / det;
  }
  bool raMinus, decMinus;
  uint32_t raMs = axisPulse(a, raRate, cal.raMinusRate, raMinus);
  uint32_t decMs = axisPulse(b, decRate, cal.decMinusRate, decMinus);
  if (pcMode()) { raMs = min(raMs, PC_MAX_PULSE_MS); decMs = min(decMs, PC_MAX_PULSE_MS); }

  bool any = false;
  if (raMs) {
    if (!drivePulse(raMinus ? St4::RA_MINUS : St4::RA_PLUS, raMs)) { if (airMissRetry()) return; stopFinder("RA pulse refused. Stopped."); return; }
    // Expected move, for the jump check: the "+" vector, reversed and at the "-" speed for a "-" pulse.
    const float k = raMinus ? -(raRate > 0 ? cal.raMinusRate / raRate : 1) : 1;
    airMissed = 0;
    jc.px += cal.raX * k * raMs / 1000.0f; jc.py += cal.raY * k * raMs / 1000.0f;
    any = true;
  }
  uint32_t decExtra = 0;
  if (decMs) {
    // Reversal: take up the backlash first, so the correction isn't lost in the gears.
    const int8_t dir = decMinus ? -1 : 1;
    if (!pcMode() && decLastDir && dir != decLastDir && decBacklashMs) {
      decExtra = decBacklashMs;
      if (decMs + decExtra > st4.maxPulseMs()) decExtra = st4.maxPulseMs() - min(decMs, st4.maxPulseMs());  // longer is refused
    }
    decLastDir = dir;
    if (!drivePulse(decMinus ? St4::DEC_MINUS : St4::DEC_PLUS, decMs + decExtra)) { if (airMissRetry()) return; stopFinder("DEC pulse refused. Stopped."); return; }
    const float k = decMinus ? -(decRate > 0 ? cal.decMinusRate / decRate : 1) : 1;
    airMissed = 0;
    jc.px += cal.decX * k * decMs / 1000.0f; jc.py += cal.decY * k * decMs / 1000.0f;
    any = true;
  }
  char extra[40] = "";
  if (decExtra) snprintf(extra, sizeof(extra), " + %lu backlash", (unsigned long)decExtra);
  char edge[24] = "";
  if (s.partial) snprintf(edge, sizeof(edge), " (%s at frame edge)", bodyLc());
  logMsg("Error %.2f px (%.1f arcmin): RA%c %lu ms, DEC%c %lu ms%s%s", lastErrPx, lastErrPx * arcsecPerPx() / 60,
       raMinus ? '-' : '+', (unsigned long)raMs, decMinus ? '-' : '+', (unsigned long)decMs, extra, edge);
  if (any) phase = Phase::WAIT_PULSE;
  else waitMs(cfg.guideEveryMs);
}

void startFinder() {
  if (tc.active) return;
  if (!camOk) { logMsg("Can't start: camera not working."); return; }
  askedBody = nextBody;
  findBody = nextBody;  // what this run looks for (the Sun unless a night mode was asked for)
  nextBody = SkyBody::SUN;
  if (findBody != SkyBody::SUN) {
    // A night body: GoTo mounts only (PC, ASIAIR, INDI), always found afresh (lastSun is the Sun's detector's).
    if (!pcMode()) { logMsg("Can't find the %s: it needs a GoTo mount (PC, ASIAIR or INDI mode).", skyBodyName(findBody)); findBody = SkyBody::SUN; return; }
    if (findBody != SkyBody::MOON && !planetsReady) { logMsg("Can't find %s yet: planets wait for the night camera test.", skyBodyName(findBody)); findBody = SkyBody::SUN; return; }
    setFiltersOff(true);
    mcNightRun();
    planetStarsN = 0;
    autoDone = true;
    autoSkip = false;
    lastStopWhy[0] = 0;
    lastSun = SunResult();
    nightExposureBegin();
    pcFind();
    return;
  }
  if (filtersOff) {
    stopFinder("The finder was last used at night, with the solar filters off. Fit both, then press Find the Sun on the page.");
    return;
  }
  if (filmCheck) {  // off by default (FilmCheck.h)
    char why[160];
    const SunResult f = captureAndAnalyse(true);  // a fresh frame: the sky as it is now
    if (filmRefusal(true, sunAltNow(), f.bg, why, sizeof(why))) { logMsg("Can't start: %s", why); return; }
  }
  if (!strcmp(exposureState(), "nofilter")) {
    logMsg("Can't start: overexposed even at the shortest exposure. Check the solar filters first.");
    return;
  }
  autoDone = true;  // Start by itself waits for the next connection now
  autoSkip = false;
  lastStopWhy[0] = 0;
  mcNewRun();  // with no target saved yet, the main camera check follows once the Sun is held
  if (pcMode()) {
    // PC mode: find the sun if it isn't in view (also for the first-time setup), else carry on.
    // With no target saved yet the finder holds the Sun in the middle of its picture.
    if (!lastSun.found) { pcFind(); return; }
    // The Sun is in view, so nothing has asked the mount yet: after a restart, with the calibration saved, the finder
    // would start holding with no link and no address (22 Dec 2026: ASIAIR at 0.0.0.0, page frozen by the retries).
    if (!pcLinked()) { stopFinder("Can't start: the mount isn't connected."); logMsg("  %s", pcError()); return; }
    if (!calUsable()) { pcBeginCal(true); return; }
    if (pcSideChanged()) { logMsg("The scope is on the other side of the mount since the last calibration: calibrating again."); pcBeginCal(true); return; }
    if (airMode()) airTrackSolar();
    beginCentring();
    return;
  }
  // ST-4: wait for the sun to be in view and still (a GoTo may still be running), then take over.
  beginWaiting();
  logMsg(lastSun.found ? "Waiting for the sun to be still…" : "Waiting for the sun: GoTo the sun now.");
}

// Calibrate now (web or case menu). thenCentre: carry on centring afterwards.
void calibrateNow(bool thenCentre) {
  if (mode == Mode::ERROR) { logMsg("Can't calibrate: %s", camOk ? "ST-4 driver not running" : camError); return; }
  if (tc.active) return;
  if (mode != Mode::IDLE) { st4.stop(); pcStop(); }
  mode = Mode::IDLE;
  beginCalibration(thenCentre && targetSet());
}

// Calibrating with something in front of the Sun would learn the wrong moves: stop, and say so.
static bool calCovered(const SunResult& s) {
  static uint32_t seen = 0;
  static int n = 0;
  if (!s.covered || s.sure) { n = 0; return false; }
  if (frameSeq != seen) { seen = frameSeq; n++; }
  if (n < 3) return false;  // one odd picture isn't it
  n = 0;
  stopFinder("Calibration stopped: something is in front of the Sun (branches or cloud?). Press Find the Sun again when it's clear.");
  return true;
}
void updateFinder() {
  const uint32_t now = millis();
  if (mode == Mode::CALIBRATING && findBody == SkyBody::SUN && calCovered(lastSun)) return;
  if (mode == Mode::FINDING || (mode == Mode::CALIBRATING && pcMode())) { pcUpdate(); return; }
  if (mode == Mode::WAITING) { waitStep(); return; }
  if (mode == Mode::CALIBRATING || mode == Mode::CENTRING) {
    if (phase == Phase::WAIT_PULSE) {
      if (driveBusy()) {
        if (now - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);  // keep the view live
        return;
      }
      waitMs(cfg.settleMs);
      return;
    }
    if (phase == Phase::WAIT) {
      if ((int32_t)(now - waitUntil) < 0) {
        if (now - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);  // keep the view live
        return;
      }
      phase = Phase::MEASURE;
    }
    SunResult s = captureAndAnalyse(true);
    if (mode == Mode::CALIBRATING && calCovered(s)) return;
    if (mode == Mode::CALIBRATING) calStep(s);
    else centreStep(s);
    return;
  }
  if (camOk && now - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);
}

// ---------------- Set target (averaged) ----------------
// countdownMs: hands-off time first, so pressing the button on the rig can't spoil the target.
void beginTargetCapture(uint32_t countdownMs) {
  if (mode == Mode::ERROR) { logMsg("Can't set target: %s", camOk ? "ST-4 driver not running" : camError); return; }
  if (mode != Mode::IDLE) stopFinder("Stopped to set the target.");
  const char* why;
  if (!canSetTarget(&why)) { logMsg("Can't set target: %s.", why); return; }
  tc = TargetCapture();
  tc.active = true;
  tc.collectAt = millis() + countdownMs;
  tc.lastFrame = frameSeq;
  if (countdownMs) logMsg("Setting target: hands off for %lu s…", (unsigned long)(countdownMs / 1000));
}

int targetCountdownS() {
  if (!tc.active) return -1;
  const int32_t left = (int32_t)(tc.collectAt - millis());
  return left > 0 ? (left + 999) / 1000 : 0;
}

void updateTargetCapture() {
  if (!tc.active) return;
  const uint32_t now = millis();
  if ((int32_t)(now - tc.collectAt) < 0) return;
  if (now - tc.lastGrabMs >= 150) { tc.lastGrabMs = now; captureAndAnalyse(false); }
  if (frameSeq == tc.lastFrame) return;
  tc.lastFrame = frameSeq;
  const char* why;
  if (!canSetTarget(&why)) { tc.active = false; logMsg("Target not set: %s.", why); return; }
  const float x = lastSun.x, y = lastSun.y;
  if (!tc.n) { tc.minX = tc.maxX = x; tc.minY = tc.maxY = y; }
  tc.minX = min(tc.minX, x); tc.maxX = max(tc.maxX, x);
  tc.minY = min(tc.minY, y); tc.maxY = max(tc.maxY, y);
  tc.sx += x; tc.sy += y; tc.n++;
  if (now - tc.collectAt < TARGET_AVG_MS || tc.n < TARGET_MIN_FRAMES) return;
  tc.active = false;
  const float spread = max(tc.maxX - tc.minX, tc.maxY - tc.minY);
  if (spread > TARGET_MAX_SPREAD_PX) {
    logMsg("Target not set: the sun moved %.1f px while measuring. Keep hands off and try again.", spread);
    return;
  }
  cfg.targetX = tc.sx / tc.n;
  cfg.targetY = tc.sy / tc.n;
  saveSettings();
  logMsg("Target set: (%.1f, %.1f), average of %d frames.", cfg.targetX, cfg.targetY, tc.n);
}

// ---------------- LED ----------------

void updateLed() {
  if (PIN_STATUS_LED < 0) return;
  const uint32_t t = millis();
  bool on;
  switch (mode) {
    case Mode::ERROR:       on = (t % 1000) < 100 || ((t % 1000) > 200 && (t % 1000) < 300); break;
    case Mode::CALIBRATING:
    case Mode::FINDING:     on = (t % 250) < 125; break;
    case Mode::WAITING:     on = (t % 1000) < 500; break;
    case Mode::CENTRING:    on = centredCount >= 2 ? true : (t % 600) < 300; break;
    default:                on = (t % 2000) < 60; break;
  }
  digitalWrite(PIN_STATUS_LED, on ? LOW : HIGH);  // active LOW
}

// ---------------- Web ----------------
static void jsonStr(String& out, const char* s) {
  out += '"';
  for (; *s; s++) {
    const char c = *s;
    switch (c) {
      case '"':  out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': break;
      case '\t': out += "\\t"; break;
      default:
        if ((uint8_t)c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += c;
    }
  }
  out += '"';
}

const char* stateText() {
  if (tc.active) return targetCountdownS() > 0 ? "SETTING TARGET (hands off)" : "SETTING TARGET (measuring)";
  switch (mode) {
    case Mode::ERROR: return "ERROR";
    case Mode::WAITING: return !wt.seen ? "WAITING (get the sun into view)" : "SUN FOUND (stop the GoTo; taking over when still)";
    case Mode::FINDING: {
      static char b[40];
      snprintf(b, sizeof(b), "%s %s", pcSpiralIndex() ? "SEARCHING FOR" : "SLEWING TO", findBody == SkyBody::SUN ? "THE SUN" : findBody == SkyBody::MOON ? "THE MOON" : bodyUc());
      return b;
    }
    case Mode::CALIBRATING: return "CALIBRATING";
    case Mode::CENTRING: return coverWaiting() ? "WAITING (something is in front of the Sun)" : airYielding() ? "WAITING FOR THE MOUNT (the ASIAIR is moving it)" : centredCount >= 2 ? "HOLDING (centred)" : "CENTRING";
    default: return "IDLE";
  }
}
const char* modeName() {
  switch (mode) {
    case Mode::ERROR: return "error";
    case Mode::WAITING: return "waiting";
    case Mode::FINDING: return "finding";
    case Mode::CALIBRATING: return "calibrating";
    case Mode::CENTRING: return "centring";
    default: return "idle";
  }
}

void handleRoot() { server.sendPage("text/html; charset=utf-8", PAGE_HTML, sizeof(PAGE_HTML) - 1); }

void handleStatus() {
  const float k = arcsecPerPx() / SIDEREAL_ARCSEC_PER_S;
  const float raRate = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY);
  const float decRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
  float errPx = 0;
  if (lastSun.found) {
    const float ex = targetX() - lastSun.x, ey = targetY() - lastSun.y;
    errPx = sqrtf(ex * ex + ey * ey);
  }
  char b[1300];
  snprintf(b, sizeof(b),
           "{\"mode\":\"%s\",\"camOk\":%s,\"w\":%d,\"h\":%d,\"frame\":%lu,"
           "\"sun\":{\"found\":%s,\"partial\":%s,\"covered\":%d,\"x\":%.2f,\"y\":%.2f,\"d\":%.1f,\"peak\":%u,\"bg\":%u},"
           "\"target\":{\"x\":%.2f,\"y\":%.2f},\"errPx\":%.2f,\"errArcmin\":%.2f,\"arcsecPerPx\":%.1f,\"expDiam\":%.1f,"
           "\"sharp\":%d,\"deadzone\":%.2f,\"cal\":{\"valid\":%s,\"raSid\":%.3f,\"decSid\":%.3f},"
           "\"cfg\":{\"aec\":%d,\"gain\":%d,\"autoexp\":%d,\"hold\":%d,\"deadzone\":%.2f,\"aggr\":%.2f,"
           "\"settle\":%lu,\"focal\":%.1f,\"caltarget\":%.1f,\"disp\":%d,\"dflip\":%d},\"fw\":\"%s\",\"targetSet\":%s,\"exp\":\"%s\","
           "\"screen\":%s,\"capturing\":%s,",
           modeName(), camOk ? "true" : "false", frameW, frameH, (unsigned long)frameSeq,
           lastSun.found ? "true" : "false", lastSun.partial ? "true" : "false", coverWaiting() || (lastSun.covered && !lastSun.sure) ? 2 : lastSun.covered ? 1 : 0, lastSun.x, lastSun.y,
           lastSun.diamPx, lastSun.peak, lastSun.bg, targetX(), targetY(), errPx, errPx * arcsecPerPx() / 60,
           arcsecPerPx(), expectedDiamPx(), lastSharpness, cfg.deadzonePx, cal.valid ? "true" : "false", raRate * k, decRate * k,
           cfg.aec, cfg.gain, cfg.autoExp ? 1 : 0, cfg.hold ? 1 : 0, cfg.deadzonePx, cfg.aggression,
           (unsigned long)cfg.settleMs, cfg.focalMm, cfg.calTargetPx, panelType(), panelFlip() ? 1 : 0, FW_BUILD,
           targetSet() ? "true" : "false", exposureState(), panelFound() ? "true" : "false", tc.active ? "true" : "false");
  String out;
  out.reserve(4200);
  out = b;
  pcStatusJson(out);
  out += ",\"wait\":{\"seen\":";
  out += waitSeen() ? "true" : "false";
  out += ",\"stillS\":";
  out += String(max(0.0f, waitStillS()), 1);
  out += "},\"heap\":";
  out += ESP.getFreeHeap();
  out += ",\"sensor\":";
  jsonStr(out, sensorName);
  out += ",\"largest\":";
  out += (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  out += ",\"board\":"; jsonStr(out, BOARD_NAME);
  if (isnan(chipC)) out += ",\"temp\":null";
  else { char t[64]; snprintf(t, sizeof(t), ",\"temp\":{\"c\":%.1f,\"max\":%.1f,\"hot\":%.0f}", chipC, chipMax, HOT_C); out += t; }
  // What's fitted: the page hides ST-4, the case screen and the case button when they aren't.
  out += ",\"hw\":{\"st4\":"; out += HAS_ST4 ? "true" : "false";
  out += ",\"screen\":"; out += panelFound() || HAS_TFT ? "true" : "false";
  out += ",\"button\":"; out += PIN_BUTTON >= 0 || HAS_TFT || (BOARD_S3 && panelFound()) ? "true" : "false";
  out += "}";
  out += ",\"psram\":"; out += psramFound() ? "true" : "false";
  out += ",\"camCore\":"; out += cameraOnOwnCore() ? "true" : "false";
  extern volatile float camGetMs, camDetMs, camSharpMs;
  out += ",\"camMs\":{\"get\":"; out += String(camGetMs, 1); out += ",\"detect\":"; out += String(camDetMs, 1);
  out += ",\"sharp\":"; out += String(camSharpMs, 1); out += "}";
  out += ",\"raOnly\":"; out += raOnly ? "true" : "false";
  out += ",\"body\":"; jsonStr(out, skyBodyName(findBody));
  out += ",\"filtersOff\":"; out += filtersOff ? "true" : "false";
  out += ",\"nightMoves\":"; out += nightMoves ? "true" : "false";
  out += ",\"nightTest\":"; out += NIGHT_TEST ? "true" : "false";
  out += ",\"filmCheck\":"; out += filmCheck ? "true" : "false";
  out += ",\"visual\":"; out += visualUse ? "true" : "false";
  out += ",\"voice\":"; voiceStatusJson(out);
  out += ",\"relay\":"; jsonStr(out, relaySetting());
  out += ",\"airKey\":"; out += airKeySet() ? "true" : "false";
  out += ",\"sunExpUs\":"; out += shootLearnedUs();
  out += ",\"useSet\":"; out += useSet ? "true" : "false";
  out += ",\"safety\":"; out += safetySeen ? "true" : "false";
  out += ",\"autoStart\":"; out += autoStart ? "true" : "false";
  out += ",\"autoNote\":"; jsonStr(out, autoStartNote());
  out += ",\"autoWait\":"; out += autoWaiting() ? "true" : "false";
  // Holding: seconds since this run first reached HOLDING, and the worst error since (arcmin). -1: not holding.
  out += ",\"holdS\":"; out += mode == Mode::CENTRING && holdSinceMs ? (long)((millis() - holdSinceMs) / 1000) : -1L;
  out += ",\"holdMax\":"; out += String(holdMaxErrPx * arcsecPerPx() / 60, 1);
  // Set target: how far through the 2 s measurement (0..100), -1 when not setting it
  out += ",\"stopWhy\":"; jsonStr(out, mode == Mode::IDLE ? lastStopWhy : "");
  out += ",\"tcPct\":";
  if (!tc.active) out += -1;
  else if ((int32_t)(millis() - tc.collectAt) < 0) out += 0;
  else out += (int)min(99UL, (unsigned long)((millis() - tc.collectAt) * 100 / TARGET_AVG_MS));
  out += ",\"mc\":"; mcStatusJson(out);
  out += ",\"decBl\":"; out += decBacklashMs;
  out += ",\"frameSize\":"; out += frameIdx;
  out += ",\"frameSizes\":[";
  for (int i = 0; i < (psramFound() ? FRAME_OPTION_N : 1); i++) { if (i) out += ','; jsonStr(out, FRAME_OPTIONS[i].name); }
  out += "],";
  out += "\"busy\":"; jsonStr(out, webDoing[0] ? webDoing : webTodoN ? webTodo[0] : "");
  out += ",\"stateText\":"; jsonStr(out, stateText());
  out += ",\"hint\":";
  if (!camOk) jsonStr(out, camError);
  else if (!strcmp(exposureState(), "nofilter"))
    jsonStr(out, "Still overexposed at the shortest exposure. CHECK THE SOLAR FILTER: it may be missing or damaged.");
  else if (!lastSun.found) jsonStr(out, lastSun.reason);
  else if (lastSun.covered) jsonStr(out, "Something is in front of the Sun");
  else if (lastSun.partial) jsonStr(out, "Sun is at the edge of the frame");
  else jsonStr(out, "");
  out += ",\"log\":[";
  const uint32_t first = logSeq > LOG_LINES ? logSeq - LOG_LINES : 0;
  for (uint32_t i = first; i < logSeq; i++) {
    if (i != first) out += ',';
    jsonStr(out, logBuf[i % LOG_LINES].c_str());
  }
  out += "]}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", out);
}

// The JPEG goes out as a chunked HTTP response, so no large output buffer is needed (boards without
// PSRAM run short of RAM). The encoder's many tiny pieces are gathered into packet-sized chunks first:
// sending each piece on its own made a 6 KB picture take up to a second.
struct JpgStage { uint8_t buf[1436]; size_t len; };
static void snapFlush(void* arg) {
  JpgStage* s = (JpgStage*)arg;
  if (s->len) server.sendContent((const char*)s->buf, s->len);
  s->len = 0;
}
static size_t snapChunk(void* arg, size_t index, const void* data, size_t len) {
  JpgStage* s = (JpgStage*)arg;
  const uint8_t* d = (const uint8_t*)data;
  size_t left = len;
  while (left) {
    const size_t n = min(left, sizeof(s->buf) - s->len);
    memcpy(s->buf + s->len, d, n);
    s->len += n; d += n; left -= n;
    if (s->len == sizeof(s->buf)) snapFlush(s);
  }
  return len;
}

void handleSnap() {
  camViewMs = millis();
  const camera_fb_t* fb = camOk ? leaseFrame() : nullptr;
  if (!fb) { releaseFrame(); server.send(503, "text/plain", "no frame"); return; }
  // Big frames are shrunk for the live view (at most 640 wide): the page scales by the picture's own
  // size, so the overlays still line up. ?full=1 sends the whole frame.
  const uint8_t* buf = fb->buf;
  int w = frameW, h = frameH;
  static uint8_t* small = nullptr;
  const int k = server.hasArg("full") ? 1 : (frameW + 639) / 640;
  if (k > 1) {
    w = frameW / k; h = frameH / k;
    if (!small) small = (uint8_t*)ps_malloc(640 * 512);
    if (small && w * h <= 640 * 512) {
      for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
          uint32_t sum = 0;
          for (int j = 0; j < k; j++) {
            const uint8_t* r = fb->buf + (y * k + j) * frameW + x * k;
            for (int i = 0; i < k; i++) sum += r[i];
          }
          small[y * w + x] = sum / (k * k);
        }
      }
      buf = small;
    } else { w = frameW; h = frameH; }
  }
  static JpgStage stage;
  stage.len = 0;
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "image/jpeg", "");
  fmt2jpg_cb((uint8_t*)buf, w * h, w, h, PIXFORMAT_GRAYSCALE, 80, snapChunk, &stage);
  releaseFrame();
  snapFlush(&stage);
  server.sendContent("");  // end of chunked response
}

// The case screen's picture for the web page's mirror: 1024 bytes, see panelBuffer().
void handleScreen() {
  const uint8_t* b = panelBuffer();
  if (!b) { server.send(503, "text/plain", "no screen buffer"); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(1024);
  server.send(200, "application/octet-stream", "");
  server.sendContent((const char*)b, 1024);
}

// Told to the page while the finder is in the middle of something with the mount: it tries again by itself.
static void webBusyReply() { server.sendHeader("Retry-After", "1"); server.send(503, "text/plain", "busy"); }
template <void (*H)()> static void whenFree() { if (webNested()) webBusyReply(); else H(); }

// The commands noted by handleCmd(), done from the loop so the page is answered meanwhile.
void webTodoRun() {
  while (webTodoN) {
    strlcpy(webDoing, webTodo[0], sizeof(webDoing));
    const SkyBody b = webTodoBody[0];
    webTodoN--;
    for (int i = 0; i < webTodoN; i++) { memcpy(webTodo[i], webTodo[i + 1], sizeof(webTodo[0])); webTodoBody[i] = webTodoBody[i + 1]; }
    if (!strcmp(webDoing, "start")) {
      if (mode == Mode::IDLE) { nextBody = b; startFinder(); }
    } else if (!strcmp(webDoing, "stop")) {
      stopAsked = false;
      if (tc.active) { tc.active = false; logMsg("Set target cancelled."); }
      if (autoWaiting()) { autoSkip = true; logMsg("Start by itself: skipped until the finder restarts (Find the Sun still works)."); }
      stopFinder("Stopped.");
    } else if (!strcmp(webDoing, "calibrate")) calibrateNow(false);
    else if (!strcmp(webDoing, "pctest")) pcTest();
    webDoing[0] = 0;
  }
  stopAsked = false;
}

void handleCmd() {
  const String c = server.arg("do");
  // The main camera check, framing and the target are the Sun's: not during a Moon or planet run.
  if (findBody != SkyBody::SUN && (c.startsWith("mc") || c.startsWith("frame") || c == "settarget" || c == "calibrate")) {
    logMsg("Not while the finder is on %s: that's for the Sun.", bodyThe());
    server.send(200, "text/plain", "ok");
    return;
  }
  if (webNested() && c != "start" && c != "stop" && c != "calibrate" && c != "time" && c != "safetyok") { webBusyReply(); return; }
  if (c == "start") {
    SkyBody nextBody = SkyBody::SUN;  // noted with the command: the global one is set when it's done
    if (server.arg("filters") == "1") setFiltersOff(false);  // both ticked on the page
    if (server.hasArg("body") && !skyBodyFromName(server.arg("body").c_str(), &nextBody)) {
      logMsg("Can't start: no such body \"%s\".", server.arg("body").c_str());
      server.send(200, "text/plain", "ok");
      return;
    }
    findPressedMs = max(1UL, (unsigned long)millis());
    lastStopWhy[0] = 0;
    webNote("start", nextBody);
  } else if (c == "stop") {
    if (!(webNested() && !strcmp(webDoing, "stop"))) {  // pressed again while it's stopping: already on it
      webTodoN = 0;  // whatever was still to do
      stopAsked = true;
      webNote("stop", SkyBody::SUN);
    }
  } else if (c == "calibrate") {
    webNote("calibrate", SkyBody::SUN);
  } else if (c == "settarget") {
    if (!tc.active) beginTargetCapture(0);  // from the phone: no countdown, just the 2 s average
  } else if (c == "pctest") {
    webNote("pctest", SkyBody::SUN);  // PC mode connection test: logs the mount and the sun's position
  } else if (c == "time") {
    pcSetTime(server.arg("t").toDouble() / 1000.0);  // the phone's clock, in case the PC's can't be read
    server.send(200, "text/plain", "ok");
    return;
  } else if (c == "nudge") {
    // PC mode: /cmd?do=nudge&dir=0..3 (N, S, E, W)&arcmin=...
    if (!pcMode()) logMsg("Nudge is for PC mode; use the mount's own controls.");
    else if (mode != Mode::IDLE || tc.active) logMsg("Nudge: stop the finder first.");
    else pcNudge(constrain(server.arg("dir").toInt(), 0, 3), constrain(server.arg("arcmin").toFloat(), 0.5f, 600.0f));
  } else if (c == "demo") {
    panelDemo(server.arg("v") == "filter" ? 1 : server.arg("v") == "error" ? 2 : 0);  // screen layout check
  } else if (c == "btn") {
    panelPress(server.arg("hold") == "1");  // the case button, from the page
  } else if (c == "pulse") {
    // Relay / opto bench test: /cmd?do=pulse&dir=0..3 (RA+, RA-, DEC+, DEC-)&ms=...
    const int d = server.arg("dir").toInt();
    const long ms = constrain(server.arg("ms").toInt(), 0, 10000);
    if (pcMode()) logMsg("Relay test is for ST-4 mode (PC mode is selected).");
    else if (mode != Mode::IDLE || tc.active) logMsg("Relay test: stop the finder first.");
    else if (d < 0 || d > 3 || ms <= 0) { server.send(400, "text/plain", "bad dir or ms"); return; }
    else {
      const St4::Result r = st4.pulse(legDir(d), (uint32_t)ms);
      logMsg("Relay test: %s for %ld ms: %s", St4::dirName(legDir(d)), ms, St4::resultName(r));
    }
  } else if (c == "apoff") {
    if (!apOffSoon()) { server.send(409, "text/plain", "not on the second network"); return; }
  } else if (c == "apkeep") {
    apKeepOn();
  } else if (c == "safetyok") {
    safetySeen = true;
  } else if (c == "autostart") {
    autoSkip = false;
    setAutoStart(server.arg("on") == "1");
  } else if (c == "mcautoon" || c == "mcautooff") {
    setMcAuto(c == "mcautoon");
  } else if (c == "resettarget") {
    mcCancel();
    mcSetFramed(false);
    cfg.targetX = cfg.targetY = -1; saveSettings();
    setAutoStart(false);
    logMsg("Target cleared. Press Find the Sun to do the first-time setup again.");
  } else if (c == "forgetexp") {
    shootForget();
  } else if (c == "learnexp") {  // bench test: as if a saved Preview at this exposure (us) had shown the Sun
    shootLearn(server.arg("us").toInt());
  } else if (c == "shoottest") {  // bench test: one Preview and Save through the ASIAIR (needs the key and the ASIAIR link)
    shootTestOn = shootStart();
    if (!shootTestOn) logMsg("Preview test: %s", shootMsg()[0] ? shootMsg() : "no ASIAIR key, or the ASIAIR isn't linked yet");
  } else if (c == "say") {  // voice test: say=N plays phrase N now (even with the voice setting off)
    voiceSayNow(server.arg("n").toInt());
  } else if (c == "mcstart") {
    mcStart();  // check with the main camera (again)
  } else if (c == "mccancel") {
    mcCancel();
  } else if (c == "mccentre") {
    mcCentre();
  } else if (c == "mcnothanks") {
    mcNoThanks();
  } else if (c == "mcyes" || c == "mcno") {
    mcAnswer(c == "mcyes");
  } else if (c == "frame") {
    // /cmd?do=frame&dir=0..3&arcmin=...: move the target a little (MainCam.ino)
    mcFrame(constrain(server.arg("dir").toInt(), 0, 3), constrain(server.arg("arcmin").toFloat(), 0.2f, 30.0f));
  } else if (c == "framesave") {
    mcFrameSave();
  } else if (c == "retrycam") {
    if (!camOk) {
      stopCamera();
      camOk = initCamera();
      if (camOk && st4Ok && mode == Mode::ERROR) mode = Mode::IDLE;
    }
  } else {
    server.send(400, "text/plain", "unknown command");
    return;
  }
  server.send(200, "text/plain", "ok");
}

// POST /airkey: the ASIAIR app's key (.pem text) as the body; an empty body removes it. Never sent back.
void handleAirKey() {
  const char* err = setAirKey(server.arg("plain").c_str());
  server.send(err ? 400 : 200, "text/plain", err ? err : "ok");
}

void handleSet() {
  bool exp = false;
  if (server.hasArg("aec"))       { cfg.aec = constrain(server.arg("aec").toInt(), 1, 1200); exp = true; }
  if (server.hasArg("gain"))      { cfg.gain = constrain(server.arg("gain").toInt(), 0, 30); exp = true; }
  if (server.hasArg("autoexp"))   cfg.autoExp = server.arg("autoexp").toInt() != 0;
  if (server.hasArg("hold"))      cfg.hold = server.arg("hold").toInt() != 0;
  if (server.hasArg("deadzone"))  cfg.deadzonePx = constrain(server.arg("deadzone").toFloat(), 0.1f, 20.0f);
  if (server.hasArg("aggr"))      cfg.aggression = constrain(server.arg("aggr").toFloat(), 0.1f, 1.0f);
  if (server.hasArg("settle"))    cfg.settleMs = constrain(server.arg("settle").toInt(), 0, 10000);
  if (server.hasArg("focal"))     cfg.focalMm = constrain(server.arg("focal").toFloat(), 2.0f, 200.0f);
  if (server.hasArg("caltarget")) cfg.calTargetPx = constrain(server.arg("caltarget").toFloat(), 2.0f, 30.0f);
  if (server.hasArg("disp"))      panelConfigure(server.arg("disp").toInt(), panelFlip());
  if (server.hasArg("dflip"))     panelConfigure(panelType(), server.arg("dflip").toInt() != 0);
  if (server.hasArg("raonly"))    setRaOnly(server.arg("raonly").toInt() != 0);
  if (server.hasArg("nightmoves")) setNightMoves(server.arg("nightmoves").toInt() != 0);
  if (server.hasArg("filmcheck")) setFilmCheck(server.arg("filmcheck").toInt() != 0);
  if (server.hasArg("use"))       setVisual(server.arg("use").toInt() != 0);
  if (server.hasArg("voice"))     setVoice(server.arg("voice").toInt() != 0);
  if (server.hasArg("relay"))     setRelay(server.arg("relay").c_str());
  if (server.hasArg("voicevol"))  setVoiceVol(server.arg("voicevol").toInt());
  if (server.hasArg("decbl"))     setDecBacklash((uint32_t)max(0L, server.arg("decbl").toInt()));
  if (server.hasArg("frame") && server.arg("frame").toInt() != frameIdx) {
    if (mode != Mode::IDLE || tc.active) logMsg("Frame size: stop the finder first.");
    else changeFrameOption(server.arg("frame").toInt());
  }
  pcHandleSet();
  if (exp && camOk) applyExposure();
  saveSettings();
  server.send(200, "text/plain", "ok");
}

// ---------------- Firmware update over WiFi ----------------
// POST /update with the sketch .bin (multipart form, field "fw"), from the page or e.g.
//   curl -F fw=@SolarFinder.ino.bin http://192.168.4.1/update
// Needs a partition scheme with two app slots (min_spiffs). The finder stops and ST-4 is inhibited
// for the whole upload; the new firmware is only switched to once it has been written and verified.
static bool updating = false;

void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  static bool refused = false;  // sent while the finder is talking to the mount: not now (handleUpdateDone says so)
  if (up.status == UPLOAD_FILE_START) refused = webNested();
  if (refused) return;
  if (up.status == UPLOAD_FILE_START) {
    stopFinder("Firmware update: receiving...");
    st4.setInhibit(true);
    updating = true;
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) logMsg("Update can't start: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.isRunning() && Update.write(up.buf, up.currentSize) != up.currentSize)
      logMsg("Update write failed: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_END) {
    if (Update.isRunning()) {
      if (Update.end(true)) logMsg("Firmware received: %u bytes", (unsigned)up.totalSize);
      else logMsg("Update failed: %s", Update.errorString());
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    logMsg("Update aborted: upload interrupted");
  }
}

void handleUpdateDone() {
  if (webNested()) { server.send(503, "text/plain", "The finder is busy with the mount. Press Stop, then try the update again."); return; }
  const bool ok = updating && Update.isFinished() && !Update.hasError();
  updating = false;
  if (!ok) {
    st4.setInhibit(false);
    server.send(500, "text/plain", String("Update failed: ") + Update.errorString() + ". The old firmware is still running.");
    return;
  }
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain", "Update OK. Restarting; reconnect in about 10 s.");
  logMsg("Update OK, restarting");
  delay(500);
  stopCamera();  // camera off, so it starts clean
  delay(100);
  ESP.restart();
}

// ---------------- Serial commands (bench use over USB) ----------------
// status : one-line summary of what the web page shows
// snap   : current frame as base64 between "SNAP <w> <h>" and "END" lines (for viewing on the Mac)
// pulse <ra+|ra-|dec+|dec-> <ms> : bench test of the relay/opto board (idle only); stop : end all pulses
// set <key> <value> : same keys as /set (aec, gain, autoexp, hold, deadzone, aggr, settle, focal, caltarget)
static void printBase64(const uint8_t* d, size_t n) {
  static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char line[77];
  int pos = 0;
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (d[i] << 16) | ((i + 1 < n ? d[i + 1] : 0) << 8) | (i + 2 < n ? d[i + 2] : 0);
    line[pos++] = tbl[(v >> 18) & 63];
    line[pos++] = tbl[(v >> 12) & 63];
    line[pos++] = i + 1 < n ? tbl[(v >> 6) & 63] : '=';
    line[pos++] = i + 2 < n ? tbl[v & 63] : '=';
    if (pos >= 76) { line[pos] = 0; Serial.println(line); pos = 0; webServe(); }
  }
  if (pos) { line[pos] = 0; Serial.println(line); }
}

void handleSerial() {
  static String buf;
  if (!serialOn) return;
  while (Serial.available()) {
    const char c = Serial.read();
    if (improvFeed((uint8_t)c)) { if (improvHeader()) buf = ""; continue; }  // WiFi setup over USB (Improv.ino)
    if (c != '\n' && c != '\r') { if (buf.length() < 80) buf += c; continue; }
    String line = buf;
    buf = "";
    line.trim();
    if (line.isEmpty()) continue;
    if (line.startsWith("heat ")) {
      const int sp = line.indexOf(' ', 5);
      const String what = line.substring(5, sp), v = sp > 0 ? line.substring(sp + 1) : "";
      const int8_t x = v == "on" ? 1 : v == "off" ? 0 : -1;
      if (what == "cam") heatCam = x; else if (what == "ps") heatPs = x;
      Serial.printf("heat: cam %d, ps %d (-1 automatic)\n", heatCam, heatPs);
      continue;
    }
#if NIGHT_TEST
    if (line.startsWith("night")) { Serial.printf("NIGHT %s\n", nightCmd(line.substring(5)).c_str()); continue; }
#endif
    if (line.startsWith("say ")) { voiceSayNow(line.substring(4).toInt()); Serial.println("ok"); continue; }
    if (line.startsWith("vol ")) { setVoiceVol(line.substring(4).toInt()); Serial.println("ok"); continue; }
    if (line.startsWith("subtest ")) {
      if (mode != Mode::IDLE && mode != Mode::ERROR) { Serial.println("finder busy: stop it first"); continue; }
      String a = line.substring(8); a.trim();
      const bool pause = a.endsWith(" nocam");
      if (pause) a = a.substring(0, a.length() - 6);
      mcSubTest(a.c_str(), pause);
      continue;
    }
    if (line == "status") {
      const float ex = targetX() - lastSun.x, ey = targetY() - lastSun.y;
      Serial.printf("STATUS mode=%s cam=%d frame=%lu sharp=%d found=%d partial=%d x=%.2f y=%.2f d=%.1f expd=%.1f area=%d "
                    "peak=%u bg=%u thr=%u err=%.2f target=%.1f,%.1f aec=%d gain=%d autoexp=%d focal=%.1f cal=%d "
                    "heap=%u largest=%u temp=%.1f wifi=%s reason=\"%s\"\n",
                    modeName(), camOk, (unsigned long)frameSeq, lastSharpness, lastSun.found, lastSun.partial, lastSun.x, lastSun.y,
                    lastSun.diamPx, expectedDiamPx(), lastSun.area, lastSun.peak, lastSun.bg, lastSun.thr,
                    lastSun.found ? sqrtf(ex * ex + ey * ey) : 0.0f, targetX(), targetY(), cfg.aec, cfg.gain,
                    cfg.autoExp, cfg.focalMm, cal.valid, (unsigned)ESP.getFreeHeap(),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (double)chipC,
                    WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "none", lastSun.found ? "" : lastSun.reason);
    } else if (line == "snap") {
      const camera_fb_t* fb = leaseFrame();
      if (!fb) { releaseFrame(); Serial.println("SNAP none"); continue; }
      Serial.printf("SNAP %d %d\n", frameW, frameH);
      printBase64(fb->buf, frameW * frameH);
      releaseFrame();
      Serial.println("END");
    } else if (line.startsWith("set ")) {
      const int sp = line.indexOf(' ', 4);
      if (sp < 0) { Serial.println("usage: set <key> <value>"); continue; }
      const String k = line.substring(4, sp), v = line.substring(sp + 1);
      if      (k == "aec")       cfg.aec = constrain(v.toInt(), 1, 1200);
      else if (k == "gain")      cfg.gain = constrain(v.toInt(), 0, 30);
      else if (k == "autoexp")   cfg.autoExp = v.toInt() != 0;
      else if (k == "hold")      cfg.hold = v.toInt() != 0;
      else if (k == "deadzone")  cfg.deadzonePx = constrain(v.toFloat(), 0.1f, 20.0f);
      else if (k == "aggr")      cfg.aggression = constrain(v.toFloat(), 0.1f, 1.0f);
      else if (k == "settle")    cfg.settleMs = constrain(v.toInt(), 0, 10000);
      else if (k == "focal")     cfg.focalMm = constrain(v.toFloat(), 2.0f, 200.0f);
      else if (k == "caltarget") cfg.calTargetPx = constrain(v.toFloat(), 2.0f, 30.0f);
      else { Serial.println("unknown key"); continue; }
      if (camOk && (k == "aec" || k == "gain")) applyExposure();
      saveSettings();
      Serial.println("ok");
    } else if (line.startsWith("pulse ")) {
      // Bench test of the relay/opto board: pulse <ra+|ra-|dec+|dec-> <ms>
      const int sp = line.indexOf(' ', 6);
      const String d = sp > 0 ? line.substring(6, sp) : "";
      const long ms = sp > 0 ? line.substring(sp + 1).toInt() : 0;
      St4::Dir dir;
      if      (d == "ra+")  dir = St4::RA_PLUS;
      else if (d == "ra-")  dir = St4::RA_MINUS;
      else if (d == "dec+") dir = St4::DEC_PLUS;
      else if (d == "dec-") dir = St4::DEC_MINUS;
      else { Serial.println("usage: pulse <ra+|ra-|dec+|dec-> <ms>"); continue; }
      if (mode != Mode::IDLE) { Serial.println("finder busy: stop it first"); continue; }
      const St4::Result r = st4.pulse(dir, ms > 0 ? (uint32_t)ms : 0);
      Serial.printf("PULSE %s %ld ms: %s\n", St4::dirName(dir), ms, St4::resultName(r));
    } else if (line == "wifi forget") {
      pcWifiForget();
    } else if (line == "factory" || line.startsWith("factory ")) {
      // factory [limit arcmin] [min sharpness]: the per-unit check before shipping (Factory.ino)
      const int a = line.indexOf(' '), b = a > 0 ? line.indexOf(' ', a + 1) : -1;
      const float lim = a > 0 ? line.substring(a + 1, b > 0 ? b : line.length()).toFloat() : 0;
      const int ms = b > 0 ? line.substring(b + 1).toInt() : 0;
      factoryTest(lim > 0 ? lim : 30.0f, ms);
    } else if (line == "stop") {
      stopFinder("Stopped (serial).");
      Serial.println("ok");
    } else {
      Serial.println("commands: status | snap | subtest <ASIAIR IP> [nocam] | set <key> <value> | pulse <dir> <ms> | factory [limit] [minsharp] | wifi forget | stop");
    }
  }
}

// ---------------- Setup / loop ----------------
void setup() {
  // ST-4 outputs off before anything else.
  St4::Pins pins;
  pins.raPlus = PIN_RA_PLUS;
  pins.raMinus = PIN_RA_MINUS;
  pins.decPlus = PIN_DEC_PLUS;
  pins.decMinus = PIN_DEC_MINUS;
  pins.activeLow = ST4_ACTIVE_LOW;
  st4Ok = HAS_ST4 ? st4.begin(pins) : true;  // no relays: the pins stay untouched, and ST-4 isn't offered

  if (PIN_FLASH_LED >= 0) { pinMode(PIN_FLASH_LED, OUTPUT); digitalWrite(PIN_FLASH_LED, LOW); }
  if (PIN_STATUS_LED >= 0) { pinMode(PIN_STATUS_LED, OUTPUT); digitalWrite(PIN_STATUS_LED, HIGH); }
  if (PIN_BUTTON >= 0) pinMode(PIN_BUTTON, INPUT_PULLUP);  // only after boot; GPIO12 must be low/floating at reset
  controlsBegin();  // knob, buzzer, status light (full build; pins of -1 are skipped)

  Serial.begin(115200);
  delay(200);
  logMsg("Solar Finder starting (build %s)", FW_BUILD);
  if (!st4Ok) logMsg("ERROR: ST-4 driver failed to start. Guiding disabled.");

  loadPrefs();
  loadFrameOption();
  loadRaOnly();
  loadNightMoves();
  loadFiltersOff();
  loadFilmCheck();
  loadVisual();
  loadVoice();
  loadRelay();
  loadAirKey();
  loadMcAuto();
  loadAutoStart();
  followLoad();
  loadDecBacklash();
  pcLoad();
  panelBegin();  // looks for the OLED (ESP32-CAM: on the serial pins; serial stays on if there isn't one)
  tftBegin();    // S3 full build: the TFT, unless an OLED was found on the same pins

  // Camera first: without PSRAM its 77 KB frame buffer must come from internal RAM, which
  // is only free in one piece before WiFi starts. The web UI still comes up to show any error.
  logMsg("Board: %s", BOARD_NAME);
  if (!psramFound()) logMsg("Warning: no PSRAM found. Using internal RAM for one frame buffer (320x240 only).");
  camOk = initCamera();
  logMsg("Free heap %u bytes, largest block %u", (unsigned)ESP.getFreeHeap(),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

  WiFi.mode(pc.ssid[0] ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD, AP_CHANNEL);
  WiFi.setSleep(false);  // no WiFi power saving: it adds delay to every reply
  logMsg("WiFi AP '%s' up. Open http://%s.local or http://%s", AP_SSID, HOST_NAME, WiFi.softAPIP().toString().c_str());
  dnsUpdate();
  if (CAPTIVE_PORTAL && !targetSet()) apCaptiveUri();
  if (MDNS.begin(HOST_NAME)) MDNS.addService("http", "tcp", 80);
  else logMsg("mDNS didn't start: use the address instead.");
  if (pc.ssid[0]) pcWifiBegin();
  if (pcMode()) logMsg(airMode() ? "ASIAIR mode: Find moves the mount through the ASIAIR."
                      : indiMode() ? "INDI mode: Find moves the mount through the rig's INDI server."
                                   : "PC mode (ASCOM Alpaca): Find moves the mount through the PC.");
  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/snap.jpg", HTTP_GET, handleSnap);
  server.on("/mainsub", HTTP_GET, handleMainSub);  // the main camera's last sub, small (MainCam.ino)
  server.on("/screen", HTTP_GET, handleScreen);
  server.on("/cmd", HTTP_ANY, handleCmd);
  server.on("/set", HTTP_ANY, whenFree<handleSet>);
#if NIGHT_TEST
  server.on("/night", HTTP_ANY, whenFree<handleNight>);   // night bench test (NightBench.ino)
  server.on("/raw.pgm", HTTP_GET, handleRawPgm);
#endif
  server.on("/airkey", HTTP_POST, whenFree<handleAirKey>);
  server.on("/scan", HTTP_ANY, whenFree<handleScan>);  // WiFi networks and ASIAIRs for the mount step (Scan.ino)
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.onNotFound([] {
    if (dnsCaptive == 1) {  // setting up: send the phone's internet check (or any other address) to the page
      String to = "http://";
      to += WiFi.softAPIP().toString();
      to += "/";
      server.sendHeader("Location", to.c_str(), true);
      server.send(302, "text/plain", "");
    } else server.send(404, "text/plain", "not found");
  });
  server.begin();
  if (!camOk || !st4Ok) mode = Mode::ERROR;
  if (cal.valid) logMsg(cal.drive != (uint8_t)Drive::ST4 ? "Saved calibration (by test slews) loaded."
                                                            : "Saved calibration loaded. Recalibrate after a meridian flip or moving the finder.");
  if (!targetSet()) logMsg("First-time setup: press Find the Sun. Then the finder checks it with your main camera.");
}

// ---- Chip temperature (S3 only; 9 Dec 2026, for the Sun day) ----
// The S3's own sensor: the chip, not the air (roughly 10-15 C above the air in the case; a few degrees accurate).
// The 8 MB PSRAM modules are rated to 65 C around them, so a warning from HOT_C on the chip. Logged every
// 10 minutes while working, with the session's highest.
#if defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(SFT_SIM)
#define HAS_TEMP 1
#else
#define HAS_TEMP 0
#endif

void tempUpdate() {
#if HAS_TEMP
  static uint32_t readAt = 0, logAt = 0;
  static bool hotSaid = false;
  if (millis() - readAt < 5000) return;
  readAt = millis();
  const float c = temperatureRead();
  if (isnan(c) || c < -20 || c > 150) return;
  chipC = c;
  if (isnan(chipMax) || c > chipMax) chipMax = c;
  if (mode != Mode::IDLE && millis() - logAt > 600000UL) {
    logAt = millis();
    logMsg("Finder temperature %.0f \xC2\xB0" "C (highest %.0f \xC2\xB0" "C).", c, chipMax);
  }
  if (c >= HOT_C && !hotSaid) { hotSaid = true; logMsg("The finder is getting hot (%.0f \xC2\xB0" "C): shade the case.", c); }
  if (c < HOT_C - 5) hotSaid = false;
#endif
}

void loop() {
  dnsUpdate();
  pcWifiKeep();
  apDns.processNextRequest();
  webDepth = 1;
  server.handleClient();
  webDepth = 0;
  webTodoRun();
  cameraPoll();
  pcService();
  scanUpdate();
  controlsUpdate();
  handleSerial();
  improvUpdate();
  updateTargetCapture();
  if (mode != Mode::ERROR) updateFinder();  // while setting the target the mode is IDLE: preview only
  mcUpdate();
  followUpdate();
  planetStarsUpdate();
  camRelaxUpdate();
  autoStartUpdate();
  panelUpdate();
  tftUpdate();
  updateLed();
  voiceUpdate();
  if (airMode()) airIdleUpdate();
  tempUpdate();
  if (shootTestOn) { const int r = shootPoll(); if (r) shootTestOn = false; }
}
