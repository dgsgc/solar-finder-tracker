// Solar Finder: centres the sun in a co-aligned finder camera and keeps it there by moving the mount over WiFi: through an
// ASIAIR (MountAir.ino), a PC's ASCOM driver (Alpaca, Mount.ino) or an INDI server (MountIndi.ino). docs/mount-modes.md.
//
// Board: ESP32-S3 camera board with PSRAM. Camera: OV2640 + 16 mm M12 lens behind ND5 solar film.
//
// PC mode (Mount.ino): Start finds the sun itself (slew + search), calibrates with two test slews,
// centres, holds, and recalibrates by itself after a meridian flip.
//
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
#ifndef SFT_SIM
#include <driver/gpio.h>
#endif
#include "img_converters.h"
#include "Config.h"
#include "SunDetect.h"
#include "SkyBody.h"
#include "MoonLimb.h"
#include "PointFind.h"
#include "Sharpness.h"
#include "StarPos.h"
#include "FilmCheck.h"
#include "WebGuard.h"
#include "MainView.h"
#include "IconPng.h"  // the Home Screen icon (tools/make_icon.py)
#include "PageGz.h"  // Page.h and its compressed copy (tools/pack_page.py)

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
const char* hostName() { return HOST_NAME; }
const char* apName() { return AP_SSID; }
DNSServer apDns;
static int dnsCaptive = -1;  // -1 not started, 0 the name only, 1 every name (captive portal)
static void dnsUpdate() {
  const int want = CAPTIVE_PORTAL && !targetSet() ? 1 : 0;
  if (want == dnsCaptive || dnsCaptive == -2) return;  // -2: the finder's own WiFi is off (Mount.ino)
  if (dnsCaptive >= 0) apDns.stop();
  apDns.setErrorReplyCode(want ? DNSReplyCode::NoError : DNSReplyCode::NonExistentDomain);
  apDns.start(53, want ? "*" : (String(hostName()) + ".local").c_str(), WiFi.softAPIP());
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
char camError[96] = "";
camera_fb_t* heldFb = nullptr; // one-buffer mode: last analysed frame, kept for /snap.jpg until the next capture
int frameIdx = 0, frameW = 320, frameH = 240;  // frame size (FRAME_OPTIONS in Config.h; set in Camera.ino)
uint32_t frameSeq = 0;
SunResult lastSun;
constexpr float HOT_C = 75;               // chip temperature warning (tempUpdate)
static bool shootTestOn = false;  // cmd=shoottest running
// Camera rate (12 Dec 2026, heat): frames on demand (camRelaxUpdate in Mount.ino); a fresh-frame request (camHurry)
// gets one at once, the live view (camViewMs) about three a second (one until 24 Dec 2026).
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
int centredCount = 0;
float holdAreaArcmin = HOLD_AREA_ARCMIN;  // 0: corrects every small drift, as up to 0.9.6 (the simulator tries both)
static int holdOut = 0;                   // readings in a row outside the area
// A planet, once centred: watched, and moved back only when it has drifted out of its area (Config.h, WATCH_*).
uint8_t watchSet = 1;                     // 0 off (centred once, then stops), 1 normal, 2 close
bool planetWatch = false;                 // watching one now
static bool watchMoved = false;           // someone else moved the mount meanwhile
static uint32_t watchJumpAt = 0;          // since when the planet has been somewhere else
float mainFieldArcmin = 0;                // the main camera's shorter side on the sky, learned while centring (0: not known)
static bool heldCover = false;            // it was held when something came in front: carries on without centring again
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
  bool once = false;  // a planet seen elsewhere in one frame: looked at again before it counts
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
  Serial.println(line);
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
// power cut: nothing starts for the Sun until the page confirms they're back on.
bool filtersOff = false;
void loadFiltersOff() { prefs.begin("solarfinder", true); filtersOff = prefs.getBool("filtoff", false); prefs.end(); }
// Both filters ticked on the page since the power came on. Never saved: after any power loss the page asks again, and
// Find the Sun from it is refused until then (owner, 27 Dec 2026).
bool filtersTicked = false;
void setFiltersOff(bool off) {
  filtersTicked = !off;
  if (off == filtersOff) return;
  filtersOff = off;
  prefs.begin("solarfinder", false); prefs.putBool("filtoff", off); prefs.end();
  if (!off) logMsg("Solar filters confirmed back on.");
}
double findBodyDiamAs = 0;        // the Moon's size now (arcsec)
bool nightMoves = false;
// Planets wait for the night camera test: refused while this is false (the release). The
// simulator sets it for each planet scenario.
bool planetsReady = MOON_PLANETS;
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
  char b[300];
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

void loadWatch() {
  prefs.begin("solarfinder", true); watchSet = min((int)prefs.getInt("watch", 1), 2); mainFieldArcmin = prefs.getFloat("mainfield", 0); prefs.end();
}
void setWatch(int v) {
  v = constrain(v, 0, 2);
  if (v == watchSet) return;
  watchSet = v;
  prefs.begin("solarfinder", false); prefs.putInt("watch", v); prefs.end();
  logMsg(v == 0 ? "Planets: centred once, then left alone." : "Planets: watched once centred, %s.", v == 2 ? "closely" : "normally");
  if (!v && planetWatch) stopFinder("Stopped watching: turned off on the page.");
}
// Learned each time the main camera is centred; 0 forgets it (another scope or camera).
void setMainField(float arcmin) {
  if (fabsf(arcmin - mainFieldArcmin) <= 0.1f * mainFieldArcmin) return;
  mainFieldArcmin = arcmin;
  prefs.begin("solarfinder", false); prefs.putFloat("mainfield", arcmin); prefs.end();
}
float watchAreaArcmin() {
  float a = watchSet == 2 ? WATCH_CLOSE_ARCMIN : WATCH_ARCMIN;
  if (mainFieldArcmin > 0) a = min(a, mainFieldArcmin / WATCH_FIELD_SHARE);
  return max(a, WATCH_MIN_ARCMIN);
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
  if (isPlanet(findBody) || nightView()) return detectPlanet(img, w, h);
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
char lastStopWhy[300] = "";

void stopFinder(const char* why) {
  if (strncmp(why, "Stopped", 7) && strncmp(why, "Firmware", 8)) strlcpy(lastStopWhy, why, sizeof(lastStopWhy));
  else lastStopWhy[0] = 0;
  if (!strncmp(why, "Stopped", 7)) pcTrackRestore();  // the mount's tracking rate back from Solar (it stays Solar on errors, to keep the Sun)
  pcStop();
  const bool nightRun = findBody != SkyBody::SUN && mode != Mode::IDLE;
  findBody = SkyBody::SUN;  // the next look is for the Sun again
  findBodyDiamAs = 0;
  if (!nightView()) nightExposureEnd();
  planetWatch = false;
  mode = Mode::IDLE;
  phase = Phase::MEASURE;
  logMsg("%s", why);
  if (nightRun) logMsg("%s", FILM_BACK_ON);
}

void waitMs(uint32_t ms) { phase = Phase::WAIT; waitUntil = millis() + ms; }

// ---------------- Moving the mount ----------------
// Imaging or visual: how the first-time check is done. Imaging with an ASIAIR reads the main camera's
// subs; visual asks whether the Sun is in the eyepiece, then the user centres it with the arrows and
// presses Done. Saved apart from Settings.
bool visualUse = false;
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
constexpr float CAL_NOISE_PX = 0.15f;  // frame-to-frame jitter of the Sun's centre (px, 1 sigma per axis)
bool calHalf = false;  // the test slews are measured, the moves not yet
bool calUsable() {
  if (calHalf) return false;
  if (pcAltaz() && isnan(calQ)) return false;  // alt-az: only a calibration that knows its field angle
  return cal.valid && cal.frameW == frameW && cal.drive == pc.drive;
}

static const char* dirName(Dir d) { static const char* const N[] = {"RA+", "RA-", "DEC+", "DEC-"}; return N[(int)d]; }
// A guide pulse. False (and logged) if it was refused.
bool drivePulse(Dir d, uint32_t ms) {
  if (pcPulse(d, ms)) return true;
  logMsg("PC mode %s pulse failed: %s", dirName(d), pcError());
  return false;
}

void jumpReset() { jc.valid = false; }
void jumpAnchor(const SunResult& s) { jc.valid = s.found; jc.x = s.x; jc.y = s.y; jc.px = jc.py = 0; }
// How far the sun is from where it should be (0 if there's nothing to compare with).
float jumpPx(const SunResult& s) {
  if (!jc.valid || !s.found) return 0;
  const float dx = s.x - (jc.x + jc.px), dy = s.y - (jc.y + jc.py);
  return sqrtf(dx * dx + dy * dy);
}

// Wait for the sun to appear and hold still (after a jump).
void beginWaiting() {
  pcStop();
  wt = Watch();
  wt.since = millis();
  wt.lastFrame = frameSeq;
  mode = Mode::WAITING;
  phase = Phase::MEASURE;
  jumpReset();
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
  holdOut = 0; heldCover = false;
  planetWatch = watchMoved = false;
  watchJumpAt = 0;
  jumpReset();
  dc = DriftCheck();
  logMsg("Centring on target (%.1f, %.1f)", targetX(), targetY());
}

void beginCalibration(bool thenCentre) { pcBeginCal(thenCentre); }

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

// Moving a watched planet back went wrong: stop, rather than learn the mount again (big moves) in the middle of a capture.
static void watchLost() {
  stopFinderf("Moving %s back to the middle didn't work, so the finder has stopped. Press Find to centre it again.", bodyThe());
}
void centreStep(const SunResult& s) {
  const uint32_t now = millis();
  // The ASIAIR flipping or slewing the mount: keep off until it's done. Asked at once if the Sun vanished or jumped.
  if (airYield(s, (!s.found && !lostSince) || jumpPx(s) > JUMP_PX)) {
    if (planetWatch && centredCount >= 2 && mode == Mode::CENTRING) watchMoved = true;
    lostSince = 0;
    centredCount = 0;
    heldCover = false;
    jumpReset();
    if (mode == Mode::CENTRING && airYielding()) waitMs(500);
    return;
  }
  // A planet being watched: whoever moved the mount wants it where it is now, so it isn't moved back.
  if (planetWatch && watchMoved) { stopFinderf("The mount was moved, so the finder has stopped watching %s. Press Find to centre it again.", bodyThe()); return; }
  // Behind branches or a cloud's edge: its centre can't be told, so leave the mount alone until it can.
  if (s.covered && !s.sure) {
    if (!coverSince) { coverSince = max(1UL, (unsigned long)now); logMsg("Something is in front of the Sun (branches or cloud?): waiting for it to clear. The mount keeps tracking."); }
    coverClearMs = 0;
    lostSince = 0;
    if (centredCount >= 2) heldCover = true;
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
    } else if (planetWatch) {  // the mount tracks the stars, and the planet with them: no hurry
      if (now - lostSince > COVER_MAX_MS) { stopFinderf("%s has been out of sight for 20 minutes, so the finder has stopped watching it.", bodyUc()); return; }
    } else if (now - lostSince > cfg.lostTimeoutMs) { stopFinderf("%s lost for too long. Stopped.", bodyUc()); return; }
    waitMs(1000);
    return;
  }
  if (lostSince) { logMsg("%s back in view.", bodyUc()); lostSince = 0; }

  const float jump = jumpPx(s);
  if (planetWatch) {  // a drift is slow: somewhere else at once is a star seen instead, or a mount moved by hand. Never follow it.
    if (jump <= JUMP_PX) watchJumpAt = 0;
    else {
      if (!watchJumpAt) { watchJumpAt = max(1UL, (unsigned long)now); logMsg("%s jumped %.0f px: leaving the mount alone.", bodyUc(), jump); }
      if (now - watchJumpAt > WATCH_JUMP_MS)
        stopFinderf("%s isn't where it was, so the finder has stopped watching it. Was the mount moved? Press Find to centre it again.", bodyUc());
      else waitMs(cfg.guideEveryMs);
      return;
    }
  }
  if (jump > JUMP_PX && isPlanet(findBody) && !jc.once) {  // one frame with a speck or a star picked instead: look again
    jc.once = true;
    waitMs(500);
    return;
  }
  if (jump <= JUMP_PX) jc.once = false;
  if (jump > JUMP_PX) {
    // Moved the opposite way to a big correction of ours: the calibration is wrong
    // (used after a meridian flip, say), not someone else moving the mount.
    const float mx = s.x - jc.x, my = s.y - jc.y, pl = sqrtf(jc.px * jc.px + jc.py * jc.py);
    if (pl > 2 && mx * jc.px + my * jc.py < 0) {
      logMsg("%s moved the wrong way: the calibration doesn't match (meridian flip?). Calibrating again.", bodyTheUc());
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
    const float noise = WRONGWAY_SIGMAS * CAL_NOISE_PX;
    if (e2 >= WRONGWAY_MIN_PX * WRONGWAY_MIN_PX && e2 >= 2 * dc.k * noise * noise) {
      const float share = (dc.ax * dc.ex + dc.ay * dc.ey) / e2;  // 1 = moved as pushed, -1 = the opposite way
      dc = DriftCheck();
      if (share < WRONGWAY_RATIO && (!pcHasPier() || airMode())) {  // with a side of pier: pcCheckPier()
        if (planetWatch) { watchLost(); return; }
        logMsg("%s moved the wrong way (%.0f%% of the way it was pushed): the calibration doesn't match "
               "(meridian flip?). Calibrating again.", bodyTheUc(), share * 100);
              beginCalibration(true);
        return;
      }
    }
  }
  jumpAnchor(s);
  if (pcCheckPier() || pcCheckTracking()) return;
  pcFieldRotate();  // alt-az: turn the calibration with the field

  float ex = targetX() - s.x, ey = targetY() - s.y;
  lastErrPx = sqrtf(ex * ex + ey * ey);
  // After a centring slew: if the error grew, the calibration is the wrong way round (a meridian flip
  // with no side of pier to read, as in ASIAIR mode). The pulse check below never sees slews.
  if (slewErrBefore > 0) {
    const float before = slewErrBefore;
    slewErrBefore = -1;
    static int again = 0;
    static uint32_t againAt = 0;
    const bool notMade = pcLandOff() && lastErrPx > before * 0.5f && lastErrPx > 3;
    if (!notMade || millis() - againAt > 60000) again = 0;
    if (notMade && again < 2) {
      // 27 Dec 2026: the ASIAIR took a GoTo 4 s after it saved a Preview, and the mount never moved. Likely still busy.
      again++; againAt = millis();
      logMsg("The mount didn't make that move. Trying again in a few seconds (%d of 2).", again);
      waitMs(6000);
      return;
    }
    if (notMade) {
      stopFinderf("Slew failed: the mount didn't go where it was sent, and %s hardly moved in the finder's picture. Check the "
                  "mount moves in its own app, then try again.", bodyThe());
      return;
    }
    if (lastErrPx > before * 1.3f + 2.0f) {
      if (planetWatch) { watchLost(); return; }
      logMsg("%s moved the wrong way after a centring slew (%.0f px off, was %.0f): the calibration doesn't match "
             "(meridian flip?). Calibrating again.", bodyTheUc(), lastErrPx, before);
      beginCalibration(true);
      return;
    }
  }
  if (holdSinceMs) holdMaxErrPx = max(holdMaxErrPx, lastErrPx);
  const bool settled = holdAreaArcmin > 0 && cfg.hold && (planetWatch || !isPlanet(findBody)) && !mcNeedsExact();
  if (heldCover) { heldCover = false; if (settled) centredCount = 2; }
  if (settled && centredCount >= 2 && lastErrPx > cfg.deadzonePx) {  // centred before: leave the mount alone inside the area
    const float area = planetWatch ? watchAreaArcmin() : holdAreaArcmin * (s.covered ? 2 : 1);
    if (lastErrPx * arcsecPerPx() / 60 <= area) holdOut = 0;
    else if (++holdOut >= (planetWatch ? WATCH_OUT_READS : HOLD_OUT_READS)) {
      holdOut = 0;
      centredCount = 0;
      logMsg("%s has drifted %.1f arcmin from the middle: moving it back.", bodyTheUc(), lastErrPx * arcsecPerPx() / 60);
    }
    if (centredCount >= 2) { waitMs(cfg.guideEveryMs); return; }
  }
  holdOut = 0;
  if (lastErrPx <= cfg.deadzonePx) {
    centredCount++;
    if (centredCount == 2 && !holdSinceMs) { holdSinceMs = max(1UL, (unsigned long)now); holdMaxErrPx = lastErrPx; }
    if (centredCount == 2) logMsg("Centred: error %.2f px (%.0f arcsec).", lastErrPx, lastErrPx * arcsecPerPx());
    if (planetWatch && centredCount == 2) logMsg("%s is back in the middle: leaving the mount alone.", bodyUc());
    if (isPlanet(findBody) && centredCount >= 2 && !planetWatch && !mcNightPending()) { planetCentred(); if (!planetWatch) return; }
    if (!cfg.hold && centredCount >= 2) { stopFinder("Centred. Stopped (hold is off)."); return; }
    waitMs(cfg.guideEveryMs);
    return;
  }
  if (centredCount >= 2) logMsg("Drifted %.2f px, correcting.", lastErrPx);
  centredCount = 0;
  // PC mode: a slew for big errors, or whenever pulses would take long (EQMOD's default guide rate is 0.1x).
  const float rRate = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY), dRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
  const float slowRate = dRate <= 0 ? rRate : min(rRate, dRate);  // px/s
  const bool slowPulses = slowRate > 0 && lastErrPx > PC_SLEW_MIN_PX && lastErrPx / slowRate > PC_SLEW_IF_PULSE_S;
  if ((lastErrPx > SLEW_CORR_PX || slowPulses) && cal.eX != 0) {
    if (pcHasPier() && pcCheckPierNow()) return;  // a flip shows in the side of pier: check before slewing
    if (pcCentreSlew(ex, ey)) { slewErrBefore = lastErrPx; phase = Phase::WAIT_PULSE; return; }
  }

  const float raRate = sqrtf(cal.raX * cal.raX + cal.raY * cal.raY);
  const float decRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
  // Solve [ra dec] * [a b]^T = error for seconds of "+" pulse on each axis.
  const float det = cal.raX * cal.decY - cal.decX * cal.raY;
  if (fabsf(det) < 1e-9f) { stopFinder("Calibration is unusable. Recalibrate."); cal.valid = false; return; }
  const float a = cfg.aggression * (ex * cal.decY - cal.decX * ey) / det;
  const float b = cfg.aggression * (cal.raX * ey - ex * cal.raY) / det;
  bool raMinus, decMinus;
  uint32_t raMs = axisPulse(a, raRate, cal.raMinusRate, raMinus);
  uint32_t decMs = axisPulse(b, decRate, cal.decMinusRate, decMinus);
  raMs = min(raMs, PC_MAX_PULSE_MS);
  decMs = min(decMs, PC_MAX_PULSE_MS);

  bool any = false;
  if (raMs) {
    if (!drivePulse(raMinus ? Dir::RA_MINUS : Dir::RA_PLUS, raMs)) { if (airMissRetry()) return; stopFinder("RA pulse refused. Stopped."); return; }
    // Expected move, for the jump check: the "+" vector, reversed and at the "-" speed for a "-" pulse.
    const float k = raMinus ? -(raRate > 0 ? cal.raMinusRate / raRate : 1) : 1;
    airMissed = 0;
    jc.px += cal.raX * k * raMs / 1000.0f; jc.py += cal.raY * k * raMs / 1000.0f;
    any = true;
  }
  if (decMs) {
    if (!drivePulse(decMinus ? Dir::DEC_MINUS : Dir::DEC_PLUS, decMs)) { if (airMissRetry()) return; stopFinder("DEC pulse refused. Stopped."); return; }
    const float k = decMinus ? -(decRate > 0 ? cal.decMinusRate / decRate : 1) : 1;
    airMissed = 0;
    jc.px += cal.decX * k * decMs / 1000.0f; jc.py += cal.decY * k * decMs / 1000.0f;
    any = true;
  }
  char edge[24] = "";
  if (s.partial) snprintf(edge, sizeof(edge), " (%s at frame edge)", bodyLc());
  logMsg("Error %.2f px (%.1f arcmin): RA%c %lu ms, DEC%c %lu ms%s", lastErrPx, lastErrPx * arcsecPerPx() / 60,
       raMinus ? '-' : '+', (unsigned long)raMs, decMinus ? '-' : '+', (unsigned long)decMs, edge);
  if (any) phase = Phase::WAIT_PULSE;
  else waitMs(cfg.guideEveryMs);
}

void startFinder() {
  if (tc.active) return;
  if (!camOk) { logMsg("Can't start: camera not working."); return; }
  askedBody = nextBody;
  nightViewEnd();
  findBody = nextBody;  // what this run looks for (the Sun unless a night mode was asked for)
  nextBody = SkyBody::SUN;
  if (findBody != SkyBody::SUN) {
    // A night body: GoTo mounts only (PC, ASIAIR, INDI), always found afresh (lastSun is the Sun's detector's).
    if (findBody != SkyBody::MOON && !planetsReady) { logMsg("Can't find %s yet: planets wait for the night camera test.", skyBodyName(findBody)); findBody = SkyBody::SUN; return; }
    setFiltersOff(true);
    mcNightRun();
    mcNewRun();  // the main camera check follows, once it's centred in the finder
    planetStarsN = 0;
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
  lastStopWhy[0] = 0;
  mcNewRun();  // with no target saved yet, the main camera check follows once the Sun is held
  // Find the sun if it isn't in view (also for the first-time setup), else carry on.
  // With no target saved yet the finder holds the Sun in the middle of its picture.
  if (!lastSun.found) { pcFind(); return; }
  // The Sun is in view, so nothing has asked the mount yet: after a restart, with the calibration saved, the finder
  // would start holding with no link and no address (22 Dec 2026: ASIAIR at 0.0.0.0, page frozen by the retries).
  if (!pcLinked()) { stopFinder("Can't start: the mount isn't connected."); logMsg("  %s", pcError()); return; }
  if (!calUsable()) { pcBeginCal(true); return; }
  if (pcSideChanged()) { logMsg("The scope is on the other side of the mount since the last calibration: calibrating again."); pcBeginCal(true); return; }
  if (airMode()) airTrackSolar();
  beginCentring();
}

// Calibrate now (web or case menu). thenCentre: carry on centring afterwards.
void calibrateNow(bool thenCentre) {
  if (mode == Mode::ERROR) { logMsg("Can't calibrate: %s", camError); return; }
  if (tc.active) return;
  if (mode != Mode::IDLE) pcStop();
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
  if (mode == Mode::FINDING || mode == Mode::CALIBRATING) { pcUpdate(); return; }
  if (mode == Mode::WAITING) { waitStep(); return; }
  if (mode == Mode::CENTRING) {
    if (phase == Phase::WAIT_PULSE) {
      if (pcBusy()) {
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
    centreStep(s);
    return;
  }
  if (camOk && now - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);
}

// ---------------- Set target (averaged) ----------------
// countdownMs: hands-off time first, so pressing the button on the rig can't spoil the target.
void beginTargetCapture(uint32_t countdownMs) {
  if (mode == Mode::ERROR) { logMsg("Can't set target: %s", camError); return; }
  nightViewEnd();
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

// Compressed for every browser: 24 KB instead of 81, which on a poor WiFi link is seconds (24 Dec 2026). Plain for a script that can't.
// A reload is a few bytes: the phone keeps its copy and asks if it's still this one (the tag is the page's own sum).
void handleRoot() {
  char tag[16];
  snprintf(tag, sizeof(tag), "\"%08lx\"", (unsigned long)PAGE_GZ_OF);
  if (server.header("If-None-Match").indexOf(tag) >= 0) {
    server.sendHeader("ETag", tag); server.sendHeader("Cache-Control", "no-cache");
    server.send(304, "text/html; charset=utf-8", "");
    return;
  }
  if (server.header("Accept-Encoding").indexOf("gzip") >= 0) server.sendPage("text/html; charset=utf-8", (const char*)PAGE_GZ, sizeof(PAGE_GZ), true, tag);
  else server.sendPage("text/html; charset=utf-8", PAGE_HTML, sizeof(PAGE_HTML) - 1, false, tag);
}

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
           "\"settle\":%lu,\"focal\":%.1f},\"fw\":\"%s\",\"targetSet\":%s,\"exp\":\"%s\","
           "\"capturing\":%s,",
           modeName(), camOk ? "true" : "false", frameW, frameH, (unsigned long)frameSeq,
           lastSun.found ? "true" : "false", lastSun.partial ? "true" : "false", coverWaiting() || (lastSun.covered && !lastSun.sure) ? 2 : lastSun.covered ? 1 : 0, lastSun.x, lastSun.y,
           lastSun.diamPx, lastSun.peak, lastSun.bg, targetX(), targetY(), errPx, errPx * arcsecPerPx() / 60,
           arcsecPerPx(), expectedDiamPx(), lastSharpness, cfg.deadzonePx, cal.valid ? "true" : "false", raRate * k, decRate * k,
           cfg.aec, cfg.gain, cfg.autoExp ? 1 : 0, cfg.hold ? 1 : 0, cfg.deadzonePx, cfg.aggression,
           (unsigned long)cfg.settleMs, cfg.focalMm, FW_BUILD,
           targetSet() ? "true" : "false", exposureState(), tc.active ? "true" : "false");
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
  out += ",\"psram\":"; out += psramFound() ? "true" : "false";
  out += ",\"camCore\":"; out += cameraOnOwnCore() ? "true" : "false";
  extern volatile float camGetMs, camDetMs, camSharpMs;
  out += ",\"camMs\":{\"get\":"; out += String(camGetMs, 1); out += ",\"detect\":"; out += String(camDetMs, 1);
  out += ",\"sharp\":"; out += String(camSharpMs, 1); out += "}";
  out += ",\"body\":"; jsonStr(out, skyBodyName(findBody));
  out += ",\"filtersOff\":"; out += filtersOff ? "true" : "false";
  out += ",\"filtersOk\":"; out += filtersTicked ? "true" : "false";
  out += ",\"nightMoves\":"; out += nightMoves ? "true" : "false";
  { char t[80]; snprintf(t, sizeof(t), ",\"watch\":{\"on\":%s,\"set\":%d,\"r\":%.1f,\"lost\":%d}", planetWatch ? "true" : "false", watchSet, watchAreaArcmin(),
             planetWatch && lostSince ? (int)((millis() - lostSince) / 1000) : 0); out += t; }
  out += ",\"nightTest\":"; out += MOON_PLANETS ? "true" : "false";
  out += ",\"filmCheck\":"; out += filmCheck ? "true" : "false";
  out += ",\"visual\":"; out += visualUse ? "true" : "false";
  out += ",\"relay\":"; jsonStr(out, relaySetting());
  out += ",\"airKey\":"; out += airKeySet() ? "true" : "false";
  out += ",\"sunExpUs\":"; out += shootLearnedUs();
  out += ",\"useSet\":"; out += useSet ? "true" : "false";
  out += ",\"safety\":"; out += safetySeen ? "true" : "false";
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

// The JPEG is gathered whole, then sent in the background (QuickServer.h): sent as it was made, a phone that dropped off
// the WiFi half way held up the finder for up to 10 s a piece (28 s seen, 24 Dec 2026).
struct JpgOut { uint8_t* buf; size_t len, cap; bool full; };
static size_t snapChunk(void* arg, size_t index, const void* data, size_t len) {
  JpgOut* s = (JpgOut*)arg;
  if (s->full || s->len + len > s->cap) { s->full = true; return len; }
  memcpy(s->buf + s->len, data, len);
  s->len += len;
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
  JpgOut out = {nullptr, 0, (size_t)w * h + 2048, false};  // a JPEG of it never comes near the size of the bare pixels
  out.buf = (uint8_t*)ps_malloc(out.cap);
  if (!out.buf) { out.cap = 24576; out.buf = (uint8_t*)malloc(out.cap); }  // a board without PSRAM
  const bool made = out.buf && fmt2jpg_cb((uint8_t*)buf, w * h, w, h, PIXFORMAT_GRAYSCALE, 80, snapChunk, &out);
  releaseFrame();
  if (!made || out.full || !out.len) { free(out.buf); server.send(503, "text/plain", "no picture"); return; }
  server.sendOwned("image/jpeg", out.buf, out.len);
}

// Told to the page while the finder is in the middle of something with the mount: it tries again by itself.
static void webBusyReply() { server.sendHeader("Retry-After", "1"); server.send(503, "text/plain", "busy"); }
template <void (*H)()> static void whenFree() { if (webNested()) webBusyReply(); else H(); }

// Commands from other websites are refused (WebGuard.h). For everything that changes or starts something.
static const char* webRefused() {
  return webRefusal(server.method() == HTTP_POST, server.header("Origin").c_str(), server.hostHeader().c_str());
}
template <void (*H)()> static void ownOnly() {
  if (const char* why = webRefused()) server.send(403, "text/plain", why); else H();
}
// A scan is started by a command; asking how it's getting on is only reading.
static void scanRoute() { if (server.hasArg("start")) ownOnly<whenFree<handleScan>>(); else whenFree<handleScan>(); }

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
      stopFinder("Stopped.");
    } else if (!strcmp(webDoing, "calibrate")) calibrateNow(false);
    else if (!strcmp(webDoing, "pctest")) pcTest();
    webDoing[0] = 0;
  }
  stopAsked = false;
}

void handleCmd() {
  const String c = server.arg("do");
  // Framing, the target and most of the main camera check are the Sun's: not during a Moon or planet run. First-time
  // setup may be done on those too: its answers, the arrows at the eyepiece, Cancel and Check again go through.
  if (findBody != SkyBody::SUN && c == "mcstart" && !targetSet()) { mcNightAsk(); server.send(200, "text/plain", "ok"); return; }
  const bool nightOk = c == "mcyes" || c == "mcno" || c == "mccancel" || ((c == "frame" || c == "framesave") && mcByHand());
  if (findBody != SkyBody::SUN && !nightOk && (c.startsWith("mc") || c.startsWith("frame") || c == "settarget" || c == "calibrate")) {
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
    if (nextBody == SkyBody::SUN && !filtersTicked) {  // a page from before the power went off, say
      strlcpy(lastStopWhy, "Check both solar filters are on: reload this page, then press Find the Sun.", sizeof(lastStopWhy));
      logMsg("Can't start: the solar filters haven't been confirmed since the power came on.");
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
    if (mode != Mode::IDLE || tc.active) logMsg("Nudge: stop the finder first.");
    else pcNudge(constrain(server.arg("dir").toInt(), 0, 3), constrain(server.arg("arcmin").toFloat(), 0.5f, 600.0f));
  } else if (c == "apoff") {
    if (!apOffSoon()) { server.send(409, "text/plain", "not on the second network"); return; }
  } else if (c == "apkeep") {
    apKeepOn();
  } else if (c == "safetyok") {
    safetySeen = true;
  } else if (c == "mcautoon" || c == "mcautooff") {
    setMcAuto(c == "mcautoon");
  } else if (c == "resettarget") {
    mcCancel();
    mcSetFramed(false);
    cfg.targetX = cfg.targetY = -1; saveSettings(); setMainField(0);
    logMsg("Target cleared. Press Find to do the first-time setup again.");
  } else if (c == "forgetexp") {
    shootForget();
  } else if (c == "learnexp") {  // bench test: as if a saved Preview at this exposure (us) had shown the Sun
    shootLearn(server.arg("us").toInt());
  } else if (c == "shoottest") {  // bench test: one Preview and Save through the ASIAIR (needs the key and the ASIAIR link)
    shootTestOn = shootStart();
    if (!shootTestOn) logMsg("Preview test: %s", shootMsg()[0] ? shootMsg() : "no ASIAIR key, or the ASIAIR isn't linked yet");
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
      if (camOk && mode == Mode::ERROR) mode = Mode::IDLE;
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
  if (server.hasArg("nightmoves")) setNightMoves(server.arg("nightmoves").toInt() != 0);
  if (server.hasArg("filmcheck")) setFilmCheck(server.arg("filmcheck").toInt() != 0);
  if (server.hasArg("watch"))     setWatch(server.arg("watch").toInt());
  if (server.hasArg("use"))       setVisual(server.arg("use").toInt() != 0);
  if (server.hasArg("relay"))     setRelay(server.arg("relay").c_str());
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
// Needs a partition scheme with two app slots (min_spiffs). The finder stops
// for the whole upload; the new firmware is only switched to once it has been written and verified.
static bool updating = false;

void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  // Sent while the finder is talking to the mount: not now (handleUpdateDone says so). Or from another website: never.
  static bool refused = false;
  if (up.status == UPLOAD_FILE_START) refused = webNested() || webRefused();
  if (refused) return;
  if (up.status == UPLOAD_FILE_START) {
    stopFinder("Firmware update: receiving...");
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
    if (line == "net" || line.startsWith("net ")) { netCmd(line.length() > 4 ? line.substring(4) : String("")); continue; }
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
      else { Serial.println("unknown key"); continue; }
      if (camOk && (k == "aec" || k == "gain")) applyExposure();
      saveSettings();
      Serial.println("ok");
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
      Serial.println("commands: status | snap | subtest <ASIAIR IP> [nocam] | set <key> <value> | factory [limit] [minsharp] | wifi forget | stop");
    }
  }
}

// ---------------- Setup / loop ----------------
void setup() {
  controlsBegin();  // the status light

  Serial.begin(115200);
  delay(200);
  logMsg("Solar Finder starting (build %s)", FW_BUILD);

  loadPrefs();
  loadFrameOption();
  loadNightMoves();
  loadWatch();
  loadFiltersOff();
  loadFilmCheck();
  loadVisual();
  loadRelay();
  loadAirKey();
  loadMcAuto();
  pcLoad();

  // Camera first: without PSRAM its 77 KB frame buffer must come from internal RAM, which
  // is only free in one piece before WiFi starts. The web UI still comes up to show any error.
  logMsg("Board: %s", BOARD_NAME);
  if (!psramFound()) logMsg("Warning: no PSRAM found. Using internal RAM for one frame buffer (320x240 only).");
  camOk = initCamera();
  logMsg("Free heap %u bytes, largest block %u", (unsigned)ESP.getFreeHeap(),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

  WiFi.mode(pc.ssid[0] ? WIFI_AP_STA : WIFI_AP);
  netWatch();
  WiFi.softAP(apName(), AP_PASSWORD, AP_CHANNEL);
  WiFi.setSleep(false);  // no WiFi power saving: it adds delay to every reply
  logMsg("Wi-Fi AP '%s' up. Open http://%s.local or http://%s", apName(), hostName(), WiFi.softAPIP().toString().c_str());
  dnsUpdate();
  if (CAPTIVE_PORTAL && !targetSet()) apCaptiveUri();
  if (MDNS.begin(hostName())) MDNS.addService("http", "tcp", 80);
  else logMsg("mDNS didn't start: use the address instead.");
  if (pc.ssid[0]) pcWifiStart();
  logMsg(airMode() ? "ASIAIR mode: Find moves the mount through the ASIAIR."
                      : indiMode() ? "INDI mode: Find moves the mount through the rig's INDI server."
                                   : "PC mode (ASCOM Alpaca): Find moves the mount through the PC.");
  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/apple-touch-icon.png", HTTP_GET, [] { server.sendPage("image/png", (const char*)ICON_PNG, sizeof(ICON_PNG)); });  // the Home Screen icon
  server.on("/snap.jpg", HTTP_GET, handleSnap);
  server.on("/mainsub", HTTP_GET, handleMainSub);  // the main camera's last sub, small (MainCam.ino)
  server.on("/cmd", HTTP_ANY, ownOnly<handleCmd>);  // HTTP_ANY: a GET is told why it's refused
  server.on("/set", HTTP_ANY, ownOnly<whenFree<handleSet>>);
#if NIGHT_TEST
  server.on("/night", HTTP_ANY, ownOnly<whenFree<handleNight>>);   // night bench test (NightBench.ino)
  server.on("/raw.pgm", HTTP_GET, handleRawPgm);
#endif
  server.on("/airkey", HTTP_POST, ownOnly<whenFree<handleAirKey>>);
  server.on("/scan", HTTP_ANY, scanRoute);  // WiFi networks and ASIAIRs for the mount step (Scan.ino)
  server.on("/update", HTTP_POST, ownOnly<handleUpdateDone>, handleUpdateUpload);
  server.onNotFound([] {
    if (dnsCaptive == 1) {  // setting up: send the phone's internet check (or any other address) to the page
      String to = "http://";
      to += WiFi.softAPIP().toString();
      to += "/";
      server.sendHeader("Location", to.c_str(), true);
      server.send(302, "text/plain", "");
    } else server.send(404, "text/plain", "not found");
  });
  static const char* WANTED[] = {"Origin", "Accept-Encoding", "If-None-Match"};  // the library keeps only the headers it's told to
  server.collectHeaders(WANTED, 3);
#ifndef SFT_SIM
  server.addMiddleware([](WebServer&, Middleware::Callback next) { server.count(); return next(); });
#endif
  server.begin();
  if (!camOk) mode = Mode::ERROR;
  if (cal.valid) logMsg("Saved calibration (by test slews) loaded.");
  if (!targetSet()) logMsg("First-time setup: press Find. Then the finder checks it with your main camera.");
}

// ---- Chip temperature (S3 only; 9 Dec 2026, for the Sun day) ----
// The S3's own sensor: the chip, not the air (roughly 10-15 C above the air in the case; a few degrees accurate).
// The 8 MB PSRAM modules are rated to 65 C around them, so a warning from HOT_C on the chip. Logged every
// 10 minutes while working, with the session's highest.
#ifndef SFT_SIM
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
  bleUpdate();
  updateTargetCapture();
  if (mode != Mode::ERROR) updateFinder();  // while setting the target the mode is IDLE: preview only
  mcUpdate();
  planetStarsUpdate();
  camRelaxUpdate();
  nightViewUpdate();
  if (airMode()) airIdleUpdate();
  tempUpdate();
  if (shootTestOn) { const int r = shootPoll(); if (r) shootTestOn = false; }
}
