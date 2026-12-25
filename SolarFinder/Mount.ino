// PC mode: moves the mount with ASCOM Alpaca requests to the PC's mount driver (docs/mount-modes.md).
//
// The mount stays plugged into the PC. ASCOM Remote (or a driver with Alpaca built in) shares the driver
// on the network; the finder sends it plain HTTP requests. One piece of code then works with any mount
// that has an ASCOM driver.
//
//   Find:      read site and time from the driver, work out where the sun is, slew there, and search
//              in a square spiral if it isn't in view.
//   Calibrate: two 0.5 deg test slews (north, then east) show how the picture moves. Seconds, not minutes.
//   Centre:    big errors with one small slew, small ones with Alpaca pulse guides; then hold.
//   Flips:     the side of pier is checked every 10 s; after a flip it calibrates again.
//
// Networking: the finder's own WiFi network stays up for the phone. If a second network is set on the
// web page (the rig's WiFi, or the PC's hotspot) the finder joins it as well. The Alpaca server is found
// by Alpaca discovery on both networks, unless an address is set.

#include <WiFiUdp.h>
#include <esp_wifi.h>
#include "SunPos.h"
#include "AlpacaParse.h"

// What we know about the Alpaca server and the mount.
struct AlpacaLink {
  IPAddress ip;
  uint16_t port = 0;
  int dev = 0;
  bool open = false;           // found, connected, and facts read
  char name[40] = "";
  char err[160] = "";          // last problem, for the page
  uint32_t txn = 0;
  double lat = 0, lon = 0;
  int eqSys = 1;               // 1 = of date (JNow), 2 = J2000
  bool canPulse = false, canSlew = false, canSolar = false, canPier = false;
  bool canLunar = false;  // the Moon add-on: Lunar tracking offered
  double grRa = 0, grDec = 0;  // guide rates, deg/s
  // Holding with MoveAxis when guide pulses don't move the mount (decided by calibration's pulse check).
  bool canMoveAxis = false, moveAxis = false, holdKnown = false;
  // Guide pulses: which way north and east really go (EQMOD's simulator sends "north" pulses south), and the
  // side of pier that was checked on (the reversal can change with it).
  int plsSgnE = 1, plsSgnN = 1, holdPier = -2;
  double grRaW = 0;             // MoveAxis: the measured west speed, axis deg/s (east is grRa; they can differ)
  // Alt-az mount (AlignmentMode 0, or set on the page): the picture turns against RA and Dec through the day,
  // so the calibration is turned with the parallactic angle; MoveAxis then moves azimuth and altitude.
  bool altaz = false;
} al;

// Mount type from the page: 0 ask the driver (AlignmentMode), 1 alt-az, 2 equatorial.
static int mountType = -1;
static int mountTypeSetting() {
  if (mountType < 0) { prefs.begin("solarfinder", true); mountType = prefs.getInt("mounttype", 0); prefs.end(); }
  return mountType;
}
bool pcAltaz() { return al.altaz && !airMode(); }

// MoveAxis timed moves (PC mode): which way + goes, measured by calibration, and the move running now.
static int axSgnE = 1, axSgnN = 1;
static int axAxis = -1;          // the axis moving, or -1
static uint32_t axUntil = 0;

// Running state for slews and pulses.
struct PcRun {
  PcStep step = PcStep::NONE;
  bool slewing = false;
  uint32_t slewStart = 0, nextPoll = 0, settleUntil = 0;
  // Find
  double bodyRa = 0, bodyDec = 0;  // where the Sun (or the night body asked for) should be
  int spiral = 0;
  int expTries = 0;  // the Moon or a planet: frames spent turning the exposure down
  // Calibration test slews
  double ra0 = 0, dec0 = 0;
  float x0 = 0, y0 = 0, xN = 0, yN = 0, xE = 0, yE = 0;
  float mx0 = 0, my0 = 0;  // ASIAIR mode: where the Sun was before a test move
  double fitX = 0, fitY = 0, fitTX = 0, fitTY = 0;  // alt-az MoveAxis: the move's picture direction (fit of x, y on t)
  float vEx = 0, vEy = 0, vWx = 0, vWy = 0;          // ...east and west moves, px/s
  uint32_t moveStart = 0, moveMs = 0;  // ...when it started, and how long it ran
  double fitN = 0, fitT = 0, fitA = 0, fitTT = 0, fitTA = 0;  // ...and a straight-line fit of position against time
  int sgnN = 1, sgnE = 1;
  bool thenCentre = false;
  bool secondPass = false, recalAfterCentre = false, movesDone = false;
  bool testing = false;  // a test move or the pulse check is running
  // Pulse guides (one at a time; a second one waits its turn)
  uint32_t pulseUntil = 0;
  int pendDir = -1;
  uint32_t pendMs = 0;
  int chkDir = 2;  // the pulse check's direction: 2 east, then 0 north
  uint32_t lastPierCheck = 0, lastTrackCheck = 0;
  // Where the last slew was sent, to check it got there (a driver can accept a slew and not move:
  // GSServer with ASCOM turned off through its SkyApi, a ZWO driver that needs reconnecting).
  double tRa = 0, tDec = 0;
  bool landCheck = false;
  bool lowSaid = false;  // the search said it leaves out points near the horizon
} pr;

// Time from the phone's web page, used when the driver can't give the time.
static double phoneEpoch = 0;
static uint32_t phoneAtMs = 0;

static char alBuf[1600];  // last reply body

// PC mode in the wide sense: the finder moves the mount over the network, through the PC's ASCOM
// driver (Alpaca), through the ASIAIR (MountAir.ino) or through an INDI server (MountIndi.ino, which
// answers the same Alpaca requests). Everything below works for all three.
static bool pierAsked = false;  // sideofpier errored: the driver has none
bool pcHasPier() { return al.canPier; }
// Each loop: ends a timed ASIAIR or MoveAxis move on time, and reads the INDI server's updates.
static void axStop();
void pcService() {
  if (indiMode()) indiService();
  if (airMode()) airService();
  else if (axAxis >= 0 && (int32_t)(millis() - axUntil) >= 0) axStop();
}

// ---------------- Settings ----------------
void pcLoad() {
  prefs.begin("solarfinder", true);
  PcConfig c;
  if (prefs.getBytes("pc", &c, sizeof(c)) == sizeof(c) && c.version == PC_CONFIG_VERSION) pc = c;
  prefs.end();
  if (pc.drive < 1 || pc.drive > 3) pc.drive = (uint8_t)Drive::ASIAIR;  // 0: ST-4, taken out
}
void pcSave() { prefs.begin("solarfinder", false); prefs.putBytes("pc", &pc, sizeof(pc)); prefs.end(); }

// Join the second network if one is set (the finder's own network stays up either way).
// The station side searching for a network that isn't there (a wrong name, or the ASIAIR off) makes the finder's
// own WiFi hard to find (8 Dec 2026: a stray "O" saved as the name hid SolarFinder). So: 20 s to join, then stop
// and try again once a minute, and not at all while a phone is on SolarFinder (the setup page stays reachable).
static uint32_t staBeganMs = 0, staRetryMs = 0;
static int pcPrevRate = -1;  // Alpaca tracking rate before the finder set Solar (-1: it didn't)
void airTrackRestore();
bool apIsOn = true, apStay = false;  // the finder's own WiFi (below)
static bool staResting = false;
// 24 Dec 2026: a look first, and a join only if the network is there. A try at one that isn't kept the radio off
// SolarFinder's channel for 20 s, and phones couldn't join it. A look asks for the network by name (so a hidden one
// answers too) on every channel, about 2 s, twice; every sixth is a full try all the same, in case the looks miss it.
static int staLook = 0;  // 0 not looking, 1 first look, 2 waiting for the second, 3 second look
static uint32_t staLookMs = 0;
constexpr int STA_FULL_EVERY = 6;
// The USB command "net" (24 Dec 2026, the page slow or not loading on an iPhone): who is on the SolarFinder WiFi, how
// strongly, and whether anything asks for the page. "net channel N" moves SolarFinder to another channel until the next
// power-up (phones drop off and join again).
#ifndef SFT_SIM
#include <esp_wifi.h>
static volatile uint32_t apJoins = 0, apLeaves = 0, apAddresses = 0, apLastJoin = 0, apLastLeave = 0;
static volatile uint8_t apLeaveWhy = 0;
void netWatch() {
  WiFi.onEvent([](arduino_event_id_t id, arduino_event_info_t i) {
    if (id == ARDUINO_EVENT_WIFI_AP_STACONNECTED) { apJoins = apJoins + 1; apLastJoin = millis(); }
    else if (id == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) { apLeaves = apLeaves + 1; apLastLeave = millis(); apLeaveWhy = i.wifi_ap_stadisconnected.reason; }
    else if (id == ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED) apAddresses = apAddresses + 1;
  });
}
void netCmd(const String& a) {
  if (a.startsWith("channel ")) {
    const int c = a.substring(8).toInt();
    if (c < 1 || c > 13 || !apIsOn || WiFi.status() == WL_CONNECTED) { Serial.println("NET channel 1 to 13, with SolarFinder on and no other WiFi joined"); return; }
    WiFi.softAP(AP_SSID, AP_PASSWORD, c);
  }
  uint8_t ch = 0; wifi_second_chan_t second;
  esp_wifi_get_channel(&ch, &second);
  wifi_sta_list_t l = {};
  esp_wifi_ap_get_sta_list(&l);
  wifi_ap_record_t home = {};
  if (esp_wifi_sta_get_ap_info(&home) == ESP_OK) {
    wifi_bandwidth_t w = WIFI_BW_HT20;
    esp_wifi_get_bandwidth(WIFI_IF_STA, &w);
    Serial.printf("NET home rssi=%d ch=%u bw=%d\n", home.rssi, home.primary, w == WIFI_BW_HT40 ? 40 : 20);
  }
  const uint32_t now = millis();
  Serial.printf("NET t=%lu ch=%u search=%d phones=%d", (unsigned long)now / 1000, ch, pc.ssid[0] && (!staResting || staLook) && WiFi.status() != WL_CONNECTED, l.num);
  for (int i = 0; i < l.num; i++) Serial.printf(" rssi=%d", l.sta[i].rssi);
  Serial.printf(" joins=%lu leaves=%lu why=%u addresses=%lu joined=%lus left=%lus asked=%lu last=%lus pages=%lu lastpage=%lus gone=%lu stuck=%lu pushed=%lu\n", (unsigned long)apJoins, (unsigned long)apLeaves,
                apLeaveWhy, (unsigned long)apAddresses, apJoins ? (unsigned long)(now - apLastJoin) / 1000 : 0, apLeaves ? (unsigned long)(now - apLastLeave) / 1000 : 0,
                (unsigned long)server.asked, server.asked ? (unsigned long)(now - server.askedMs) / 1000 : 0, (unsigned long)server.pages,
                server.pages ? (unsigned long)(now - server.pagesMs) / 1000 : 0, (unsigned long)server.gone_, (unsigned long)server.stuck, (unsigned long)server.pushed);
}
#else
void netWatch() {}
void netCmd(const String&) {}
#endif
// After STA_FAST_TRIES failed tries a minute apart, it tries every 5 minutes: each try searches every channel at full
// power for 20 s, and out of range that kept the chip 9 deg C hotter (11 Dec 2026: 71 deg C on the desk, against 62
// connected). Anything that starts a join by hand (the page, Save and join) goes back to a minute.
constexpr int STA_FAST_TRIES = 3;
constexpr uint32_t STA_RETRY_FAST_MS = 60000, STA_RETRY_SLOW_MS = 300000;
static int staFails = 0;
static void pcWifiJoin();
// In range, but it turns the finder away (twice in one try): nearly always the wrong password.
static volatile uint8_t staRefusals = 0;
bool staRefused() { return staRefusals >= 2 && WiFi.status() != WL_CONNECTED; }
bool staWaiting() { return pc.ssid[0] && WiFi.status() != WL_CONNECTED; }
static void staWatch() {
#ifndef SFT_SIM
  static bool on = false;
  if (on) return;
  on = true;
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t i) {
    const uint8_t r = i.wifi_sta_disconnected.reason;
    if (r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_AUTH_FAIL) { if (staRefusals < 200) staRefusals = staRefusals + 1; }
    else if (r == WIFI_REASON_NO_AP_FOUND) staRefusals = 0;  // out of range: that's waiting, not refused
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
#endif
}

void pcWifiBegin() {
  staRefusals = 0;
  staFails = 0;
  pcWifiJoin();
}
#ifdef SFT_SIM
static void staLookBegin() { pcWifiJoin(); }
static void staLookEnd() {}
static void staLookUpdate() {}
#else
static bool staLookScan() { return WiFi.scanNetworks(true, true, false, 120, 0, pc.ssid) != WIFI_SCAN_FAILED; }
static void staLookBegin() {
  staResting = true; staRetryMs = staLookMs = millis();
  staLook = 1;
  if (!staLookScan()) { staLook = 0; pcWifiJoin(); }  // can't look: try as before
}
static void staLookEnd() {  // before anything else uses the radio's search
  if (!staLook) return;
  if (staLook != 2) { esp_wifi_scan_stop(); delay(50); }
  WiFi.scanDelete();
  staLook = 0;
}
static void staNotThere() {
  if (++staFails == 1) logMsg("WiFi '%s' isn't in range: looking again every minute (not while a phone is on SolarFinder).", pc.ssid);
  else if (staFails == STA_FAST_TRIES) logMsg("WiFi '%s' still isn't in range: looking every 5 minutes now. Save and join on the page tries at once.", pc.ssid);
}
static void staLookUpdate() {
  const uint32_t now = millis();
  if (staLook == 2) {
    if (now - staLookMs < 2000) return;
    if (WiFi.softAPgetStationNum() > 0) { staLook = 0; return; }  // a phone came in between: leave it alone
    staLook = 3; staLookMs = now;
    if (!staLookScan()) staLook = 0;
    return;
  }
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING && now - staLookMs < 10000) return;
  WiFi.scanDelete();
  if (n > 0) { staLook = 0; pcWifiJoin(); return; }
  if (staLook == 1) { staLook = 2; staLookMs = now; return; }
  staLook = 0; staRetryMs = now;
  staNotThere();
}
#endif
// At power-up: a look first. (Save and join, and WiFi over USB, try at once: pcWifiBegin.)
void pcWifiStart() { staRefusals = 0; staFails = 0; staWatch(); staLookBegin(); }
static void pcWifiJoin() {
  staLookEnd();
  staResting = false; staRetryMs = 0;
  if (!pc.ssid[0]) { staDrop(); apOn(); return; }
  WiFi.mode(apIsOn ? WIFI_AP_STA : WIFI_STA);
  staDrop();  // still trying the last one: it would refuse the new details
  staWatch();
#ifndef SFT_SIM
  // An IPv6 address of its own on this WiFi: phones and computers ask for one with sft.local, and with no answer waited
  // about 5 s before using the ordinary address (22 Dec 2026).
  WiFi.enableIPv6(true);
#endif
  WiFi.setAutoReconnect(true);
  WiFi.begin(pc.ssid, pc.pass);
  staBeganMs = millis();
  static const char* const FOR[] = {"", " for PC mode", " for the ASIAIR", " for INDI"};
  logMsg("Joining WiFi '%s'%s…", pc.ssid, pc.drive < 4 ? FOR[pc.drive] : "");
}
void pcWifiKeep() {
  apKeep();
  if (!pc.ssid[0]) return;
  const uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED) { staResting = false; staFails = 0; staRefusals = 0; return; }
  if (staLook) { staLookUpdate(); return; }
  if (!staResting) {
    if (now - staBeganMs < 20000) return;
    staDrop();
    staResting = true; staRetryMs = now;
    if (++staFails == 1) logMsg("Can't join WiFi '%s': trying again every minute (not while a phone is on SolarFinder).", pc.ssid);
    else if (staFails == STA_FAST_TRIES) logMsg("Still can't join WiFi '%s': trying every 5 minutes now (saves heat). Save and join on the page tries at once.", pc.ssid);
    return;
  }
  if (now - staRetryMs < (staFails >= STA_FAST_TRIES ? STA_RETRY_SLOW_MS : STA_RETRY_FAST_MS)) return;
  staRetryMs = now;
  if (WiFi.softAPgetStationNum() > 0) return;  // someone's on the setup page: leave SolarFinder alone
  static int looks = 0;
  if (++looks % STA_FULL_EVERY == 0) pcWifiJoin(); else staLookBegin();
}
// Stops trying to join for now (as between tries): a WiFi search can't start while it's joining.
// WiFi.disconnect() does nothing unless it has joined, and while the radio is joining it refuses a search or a new
// network ("sta is connecting, cannot set config"), so this stops it directly (found 22 Dec 2026).
static void staDrop() {
  WiFi.setAutoReconnect(false);
  esp_wifi_disconnect();
  delay(100);  // the radio lets go a moment later
}
void pcWifiPause() {
  staLookEnd();
  staDrop();
  staResting = true; staRetryMs = millis();
}
void pcWifiForget() { staLookEnd(); pc.ssid[0] = 0; pc.pass[0] = 0; pcSave(); pcWifiBegin(); WiFi.mode(WIFI_AP); logMsg("WiFi to join cleared."); }

// The finder's own WiFi off once it's on the second network (8 Dec 2026), so the phone goes back to its usual WiFi
// (internet, the ASIAIR app) and the finder's radio serves one network. Safety nets, so it can always be reached:
//   - on at every power-up for 2 minutes;
//   - only turned off while the second network is joined, and by itself only with the mount link working, the finder
//     idle or holding steadily, and no phone on SolarFinder (the page asks first, with a countdown, when the phone is on it: apoff / apkeep);
//   - back on if the second network is lost for 30 s, or the WiFi to join is cleared (then 2 minutes again);
//   - "Keep it on" keeps it on until the next power-up.
static uint32_t apHoldUntil = 120000, apOffAtMs = 0, staLostMs = 0;
void apOn() {
  if (apIsOn) return;
  WiFi.mode(pc.ssid[0] ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD, AP_CHANNEL);
  apIsOn = true; apOffAtMs = 0; apHoldUntil = millis() + 120000;
  dnsCaptive = -1; dnsUpdate();
  logMsg("SolarFinder WiFi back on.");
}
static void apOffNow() {
  if (!apIsOn || WiFi.status() != WL_CONNECTED) return;
  apDns.stop(); dnsCaptive = -2;  // -2: off with the AP
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apIsOn = false; apOffAtMs = 0;
  logMsg("SolarFinder WiFi off: the finder is http://%s.local or http://%s on '%s'.", HOST_NAME, WiFi.localIP().toString().c_str(), pc.ssid);
}
// The page's buttons: off in a few seconds (so the reply gets back first), or keep it on.
bool apOffSoon() { if (!apIsOn || WiFi.status() != WL_CONNECTED) return false; apStay = false; apOffAtMs = millis() + 3000; return true; }
void apKeepOn() { apStay = true; apOffAtMs = 0; logMsg("SolarFinder WiFi kept on until the next power-up."); }
void apKeep() {
  const uint32_t now = millis();
  const bool sta = pc.ssid[0] && WiFi.status() == WL_CONNECTED;
  if (!apIsOn) {
    if (sta) { staLostMs = 0; return; }
    if (!pc.ssid[0]) { apOn(); return; }
    if (!staLostMs) staLostMs = now;
    if (now - staLostMs > 30000) { staLostMs = 0; apOn(); }
    return;
  }
  if (apOffAtMs && (int32_t)(now - apOffAtMs) >= 0) { apOffNow(); return; }
  // By itself: idle, or holding the Sun steadily (not mid-slew, calibrating or first centring), so the radio isn't
  // changed while the mount is being moved a long way.
  const bool steady = mode == Mode::IDLE || (mode == Mode::CENTRING && centredCount >= 2 && !pr.slewing);
  if (sta && !apStay && al.open && (int32_t)(now - apHoldUntil) >= 0 && WiFi.softAPgetStationNum() == 0 && steady) apOffNow();
}

const char* pcStaText() {
  static char b[48];
  if (!pc.ssid[0]) return "not set";
  if (WiFi.status() == WL_CONNECTED) { snprintf(b, sizeof(b), "joined, %s", WiFi.localIP().toString().c_str()); return b; }
  if (staRefused()) return "refused: check the password";
  return staResting && staFails ? (staFails >= STA_FAST_TRIES ? "can't find it, trying again every 5 minutes" : "can't find it, trying again every minute") : "not joined yet";
}

void pcSetTime(double epochSec) { phoneEpoch = epochSec; phoneAtMs = millis(); }

// ---------------- HTTP ----------------
// One Alpaca request (alGet / alPut for the usual 2 s timeout). method "GET" or "PUT"; what is "telescope/<dev>/<what>" unless it starts with '/'.
// params: form fields for PUT (without the client fields). The reply body ends up in alBuf.
// Returns true for HTTP 200 with ErrorNumber 0; otherwise al.err says what went wrong.
bool alpacaCall(const char* method, const char* what, const char* params, uint32_t timeoutMs) {
  if (indiMode()) return indiCall(method, what, params, timeoutMs);  // INDI mode answers the same requests (MountIndi.ino)
  alBuf[0] = 0;
  char path[96];
  if (what[0] == '/') snprintf(path, sizeof(path), "%s", what);
  else snprintf(path, sizeof(path), "/api/v1/telescope/%d/%s", al.dev, what);
  const uint32_t txn = ++al.txn;
  char body[160] = "";
  const bool put = !strcmp(method, "PUT");
  if (put) snprintf(body, sizeof(body), "%s%sClientID=7&ClientTransactionID=%lu", params ? params : "", params ? "&" : "", (unsigned long)txn);

  WiFiClient c;
  // One retry: a single missed connection on WiFi is common and shouldn't stop a Find.
  if (!c.connect(al.ip, al.port, timeoutMs) && (delay(200), !c.connect(al.ip, al.port, timeoutMs))) {
    snprintf(al.err, sizeof(al.err), "No answer from %s:%u", al.ip.toString().c_str(), al.port);
    al.open = false;
    return false;
  }
  c.setTimeout((timeoutMs + 999) / 1000);
  // HTTP/1.0, so the reply is never chunked and ends when the server closes the connection.
  if (put)
    c.printf("PUT %s HTTP/1.0\r\nHost: %s\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n\r\n%s",
             path, al.ip.toString().c_str(), (unsigned)strlen(body), body);
  else
    c.printf("GET %s%cClientID=7&ClientTransactionID=%lu HTTP/1.0\r\nHost: %s\r\n\r\n", path, strchr(path, '?') ? '&' : '?',
             (unsigned long)txn, al.ip.toString().c_str());

  const uint32_t deadline = millis() + timeoutMs;
  size_t n = 0;
  bool inBody = false;
  int status = 0;
  char line[96];
  size_t ln = 0;
  while ((int32_t)(deadline - millis()) > 0) {
    if (!c.available()) {
      if (!c.connected()) break;
      delay(2);
      continue;
    }
    const char ch = c.read();
    if (inBody) { if (n + 1 < sizeof(alBuf)) alBuf[n++] = ch; continue; }
    if (ch == '\n') {
      line[ln] = 0;
      if (ln && line[ln - 1] == '\r') line[--ln] = 0;
      if (!status && !strncmp(line, "HTTP/", 5)) status = atoi(strchr(line, ' ') ? strchr(line, ' ') + 1 : "0");
      if (ln == 0) inBody = true;
      ln = 0;
    } else if (ln + 1 < sizeof(line)) line[ln++] = ch;
  }
  alBuf[n] = 0;
  c.stop();
  if (status != 200) {
    snprintf(al.err, sizeof(al.err), "%s %s: HTTP %d %.60s", method, what, status, alBuf);
    return false;
  }
  if (what[0] == '/') return true;  // management requests: no ErrorNumber check here
  char msg[90];
  const int e = apError(alBuf, msg, sizeof(msg));
  if (e) {
    snprintf(al.err, sizeof(al.err), "%s: %s (%d)", what, msg, e);
    return false;
  }
  return true;
}

bool alGet(const char* what) { return alpacaCall("GET", what, nullptr, 2000); }
bool alPut(const char* what, const char* params) { return alpacaCall("PUT", what, params, 2000); }

static bool getNum(const char* what, double* v) { return alGet(what) && apNumber(alBuf, "Value", v); }
static bool getBool(const char* what, bool* v) { return alGet(what) && apBool(alBuf, "Value", v); }

// ---------------- Finding the server and opening the mount ----------------
static bool discover() {
  WiFiUDP udp;
  if (!udp.begin(32228)) { snprintf(al.err, sizeof(al.err), "Discovery: no UDP socket"); return false; }
  IPAddress targets[2];
  int nt = 0;
  if (WiFi.status() == WL_CONNECTED) targets[nt++] = WiFi.broadcastIP();
  targets[nt++] = WiFi.softAPBroadcastIP();
  for (int i = 0; i < nt; i++) {
    udp.beginPacket(targets[i], 32227);
    udp.print("alpacadiscovery1");
    udp.endPacket();
  }
  const uint32_t until = millis() + 1500;
  bool found = false;
  while (!found && (int32_t)(until - millis()) > 0) {
    if (udp.parsePacket()) {
      char b[80];
      const int len = udp.read(b, sizeof(b) - 1);
      b[len > 0 ? len : 0] = 0;
      double port;
      if (apNumber(b, "AlpacaPort", &port)) { al.ip = udp.remoteIP(); al.port = (uint16_t)port; found = true; }
    }
    delay(10);
  }
  udp.stop();
  if (!found)
    snprintf(al.err, sizeof(al.err), "No Alpaca server found on %s. Is ASCOM Remote running, and allowed through the firewall?",
             WiFi.status() == WL_CONNECTED ? "either network" : "the finder's network (second network not joined)");
  return found;
}

// Finds the server, connects to the mount and reads what PC mode needs. Blocks for up to a few seconds.
bool pcOpen() {
  if (airMode()) { al.altaz = false; return airOpen(); }  // alt-az through the ASIAIR: not yet
  al.open = false;
  al.err[0] = 0;
  if (indiMode()) {
    if (!indiOpen()) return false;  // finds the server and picks the mount
  } else if (pc.host[0]) {
    IPAddress ip;
    if (!ip.fromString(pc.host) && !WiFi.hostByName(pc.host, ip)) {
      snprintf(al.err, sizeof(al.err), "Can't find PC '%s'", pc.host);
      return false;
    }
    al.ip = ip;
    al.port = pc.port;
  } else if (!discover()) {
    return false;
  }
  if (indiMode()) {
    // the device was picked by indiOpen()
  } else if (pc.dev >= 0) {
    al.dev = pc.dev;
    al.name[0] = 0;
  } else {
    if (!alGet("/management/v1/configureddevices")) return false;
    const int d = apFirstDevice(alBuf, "Telescope", al.name, sizeof(al.name));
    if (d < 0) { snprintf(al.err, sizeof(al.err), "The Alpaca server at %s has no telescope (mount) device", al.ip.toString().c_str()); return false; }
    al.dev = d;
  }
  bool conn = false;
  if (!getBool("connected", &conn)) return false;
  if (!conn) {
    logMsg("PC mode: connecting to the mount…");
    if (!alpacaCall("PUT", "connected", "Connected=True", 15000)) return false;
  }
  if (!getNum("sitelatitude", &al.lat) || !getNum("sitelongitude", &al.lon)) return false;
  if (fabs(al.lat) < 0.01 && fabs(al.lon) < 0.01) {
    // Not set (0, 0 is in the sea off Africa): the sun's position would be wrong for every slew.
    snprintf(al.err, sizeof(al.err), indiMode() ? "The mount's site is 0, 0: set the site in Ekos (or the mount's INDI driver)"
                                                : "The mount's site is 0, 0: set the latitude and longitude in the mount driver");
    return false;
  }
  double v;
  al.eqSys = getNum("equatorialsystem", &v) ? (int)v : 1;
  if (!getBool("canslewasync", &al.canSlew)) al.canSlew = false;
  if (!getBool("canpulseguide", &al.canPulse)) al.canPulse = false;
  al.canSolar = al.canLunar = false;
  if (alGet("trackingrates")) { al.canSolar = apArrayHas(alBuf, 2); al.canLunar = apArrayHas(alBuf, 1); }
  al.canPier = getNum("sideofpier", &v) && v >= 0;
  bool m0 = false, m1 = false;
  al.canMoveAxis = getBool("canmoveaxis?Axis=0", &m0) && m0 && getBool("canmoveaxis?Axis=1", &m1) && m1;
  {
    const int mt = mountTypeSetting();
    double am = -1;
    const bool asked = mt == 0 && getNum("alignmentmode", &am);  // 0 alt-az, 1 polar (fork on a wedge), 2 German
    const bool was = al.altaz;
    al.altaz = mt == 1 || (asked && am == 0);
    if (al.altaz && !was)
      logMsg("Alt-az mount (%s): the finder turns its calibration as the field rotates.", mt == 1 ? "set on the page" : "the driver says so");
  }
  if (!al.holdKnown) {  // what the last calibration found, until this one checks again
    prefs.begin("solarfinder", true);
    const int h = prefs.getInt("pchold", 0);
    prefs.end();
    al.moveAxis = (h & 1) && al.canMoveAxis;
    axSgnE = h & 2 ? -1 : 1;
    axSgnN = h & 4 ? -1 : 1;
    al.plsSgnE = h & 8 ? -1 : 1;
    al.plsSgnN = h & 16 ? -1 : 1;
  }
  pierAsked = !al.canPier && !getNum("sideofpier", &v);  // an error: don't ask again; -1: ask after slews
  const double defRate = 0.5 * 15.041 / 3600.0;  // 0.5x sidereal, deg/s
  if (!getNum("guideraterightascension", &al.grRa) || al.grRa <= 0) al.grRa = defRate;
  if (!getNum("guideratedeclination", &al.grDec) || al.grDec <= 0) al.grDec = al.grRa;
  al.err[0] = 0;
  if (!al.canSlew) { snprintf(al.err, sizeof(al.err), "This mount driver can't slew (CanSlewAsync is false)"); return false; }
  al.open = true;
  return true;
}

// UTC now, from the driver (best: it's the clock the mount uses), else the phone. -1 if neither.
static double utcNow() {
  if (airMode()) return airUtc(phoneAtMs ? phoneEpoch + (millis() - phoneAtMs) / 1000.0 : -1);
  char t[48];
  if (alGet("utcdate") && apString(alBuf, "Value", t, sizeof(t))) {
    const double u = sunParseIsoUtc(t);
    if (u > 0) return u;
  }
  if (phoneAtMs) return phoneEpoch + (millis() - phoneAtMs) / 1000.0;
  return -1;
}

// ---------------- Alt-az: field rotation ----------------
// The time for the field angle: asked of the driver every 10 minutes, counted on the finder's clock between.
static double fieldUtc0 = -1;
static uint32_t fieldUtcMs = 0;
static double fieldUtc() {
  if (fieldUtc0 < 0 || millis() - fieldUtcMs > 600000UL) {
    const double u = utcNow();
    if (u > 0) { fieldUtc0 = u; fieldUtcMs = millis(); }
  }
  return fieldUtc0 < 0 ? -1 : fieldUtc0 + (millis() - fieldUtcMs) / 1000.0;
}

// The parallactic angle (deg) at the Sun (or the Moon or planet) now, which the finder is pointed at; NAN without a time.
static double fieldQ() {
  const double u = fieldUtc();
  if (u < 0) return NAN;
  const SkyBodyPos s = skyBodyPosition(findBody, u, al.lat, al.lon, false);
  return parallacticDeg(s.raHours, s.decDeg, u, al.lat, al.lon);
}

static void turnVec(float* x, float* y, float c, float s) {
  const float nx = *x * c - *y * s, ny = *x * s + *y * c;
  *x = nx; *y = ny;
}

// While holding on an alt-az mount: turn the calibration by the change in the field angle since it was last
// turned. RA and Dec turn against the camera by the change in the parallactic angle, the same way round as the
// picture if north-then-east goes round the picture the same way as x-then-y (else the other way). Guide pulses
// (RA and Dec, which the driver turns into azimuth and altitude) turn with it; MoveAxis moves of the azimuth and
// altitude axes don't (those are fixed against the camera).
void pcFieldRotate() {
  static uint32_t lastMs = 0, savedMs = 0;
  static float sinceLog = 0;
  if (!pcAltaz() || !cal.valid || isnan(calQ)) return;
  if (lastMs && millis() - lastMs < 5000) return;
  lastMs = millis();
  const double q = fieldQ();
  if (isnan(q)) return;
  double dq = fmod(q - calQ + 540.0, 360.0) - 180.0;
  if (fabs(dq) < 0.2) return;
  const float det = cal.eX * cal.nY - cal.nX * cal.eY;
  const float th = (det >= 0 ? 1 : -1) * dq * M_PI / 180, c = cosf(th), s = sinf(th);
  turnVec(&cal.eX, &cal.eY, c, s);
  turnVec(&cal.nX, &cal.nY, c, s);
  if (!al.moveAxis) { turnVec(&cal.raX, &cal.raY, c, s); turnVec(&cal.decX, &cal.decY, c, s); }
  calQ = q;
  sinceLog += dq;
  if (fabsf(sinceLog) >= 5) { logMsg("Field rotation: calibration turned %.0f deg (field angle now %.0f deg).", sinceLog, q); sinceLog = 0; }
  if (!savedMs || millis() - savedMs > 120000UL) { savedMs = millis(); saveCalibration(); }
}

// The ZWO AM driver (6 Dec 2026) says -1 (unknown) at the home position and only gives a side once the
// mount has slewed, so a driver that said -1 when connecting is asked again (until it answers or errors).
static int pierSide() {
  if (airMode()) return al.canPier ? airPier() : -1;
  double v;
  if (!al.canPier && pierAsked) return -1;
  if (!getNum("sideofpier", &v)) { pierAsked = true; al.canPier = false; return -1; }
  if (v >= 0) al.canPier = true;
  return al.canPier ? (int)v : -1;
}

// Connection test from the web page: logs what the finder knows about the mount and the sun.
void pcTest() {
  if (!pcOpen()) { logMsg("PC mode test: %s", al.err); return; }
  logMsg("PC mode: mount '%s' (device %d) at %s:%u", al.name[0] ? al.name : "?", al.dev, al.ip.toString().c_str(), al.port);
  logMsg("  site %.3f, %.3f; %s coords; pulse guide %s, solar rate %s, side of pier %s; guide %.2fx/%.2fx sidereal",
         al.lat, al.lon, al.eqSys == 2 ? "J2000" : "of-date", al.canPulse ? "yes" : "NO", al.canSolar ? "yes" : "no",
         al.canPier ? "yes" : "no", al.grRa * 3600 / 15.041, al.grDec * 3600 / 15.041);
  const double u = utcNow();
  if (u < 0) { logMsg("  No time from the PC or the phone."); return; }
  const SunPos s = sunPosition(u, al.lat, al.lon, al.eqSys == 2);
  logMsg("  Sun: RA %.3f h, Dec %.2f, altitude %.1f deg", s.raHours, s.decDeg, s.altDeg);
}

// ---------------- Start by itself ----------------
// Opt-in, and only once a target is saved (the first-time setup done) and the user has confirmed on the
// page that they know the mount will move without a press. Wireless routes only (ST-4 needs the user's
// GoTo). While idle it checks every 20 s whether the mount can be reached (the ASIAIR app has connected
// it and set the site; the PC or INDI driver answers, and is connected if it wasn't) and the Sun is up,
// then starts Find once. Not again until the link drops and comes back (an ASIAIR restart, say) or the
// finder restarts, so Stop stays stopped.
// autoStart and autoDone live in SolarFinder.ino (used there first).
static uint32_t autoProbeAt = 0;
static bool autoProbed = false;
static char autoNote[120] = "";

void loadAutoStart() { prefs.begin("solarfinder", true); autoStart = prefs.getBool("autostart", false); prefs.end(); }
static void saveAutoStart() { prefs.begin("solarfinder", false); prefs.putBool("autostart", autoStart); prefs.end(); }
void setAutoStart(bool on) {
  if (on && !targetSet()) { logMsg("Start by itself: finish the first-time setup first."); return; }
  if (on == autoStart) return;
  autoStart = on;
  autoProbed = false;
  autoNote[0] = 0;
  saveAutoStart();
  logMsg(on ? "Start by itself on: Find starts once the mount is connected and the Sun is up." : "Start by itself off.");
}
const char* autoStartNote() { return autoStart ? autoNote : ""; }
// Waiting to start by itself: the page shows FINDING THE SUN with what it waits for, and Stop skips it.
bool autoWaiting() { return autoStart && targetSet() && !autoDone && !autoSkip && mode == Mode::IDLE && !tc.active; }

static int mountWokeAtHome();  // below
void autoStartUpdate() {
  if (!autoStart) return;
  if (!targetSet()) { autoStart = false; saveAutoStart(); logMsg("Start by itself turned off (no saved target)."); return; }
  if (mode != Mode::IDLE || tc.active || !camOk || autoSkip) return;
  if (filtersOff) { strlcpy(autoNote, "Last used at night: fit both solar filters, then press Find the Sun.", sizeof(autoNote)); return; }
  const uint32_t now = millis();
  if (autoProbed && now - autoProbeAt < 20000) return;
  if (!autoProbed && now < 5000) return;  // let the WiFi come up first
  autoProbed = true;
  autoProbeAt = now;
  if (!pcOpen()) {
    autoDone = false;
    if (airMode() && (strstr(al.err, "0, 0") || strstr(al.err, "not connected"))) strlcpy(autoNote, "Waiting for the ASIAIR: open the ASIAIR app and connect the mount.", sizeof(autoNote));
    else snprintf(autoNote, sizeof(autoNote), "Waiting for the mount: %s", al.err);
    return;
  }
  if (autoDone) { strlcpy(autoNote, "Started once since the mount connected. Press Find the Sun to start again.", sizeof(autoNote)); return; }
  const double u = utcNow();
  if (u < 0) { strlcpy(autoNote, "Waiting for the time from the mount.", sizeof(autoNote)); return; }
  const SunPos s = sunPosition(u, al.lat, al.lon, al.eqSys == 2);
  if (s.altDeg < MIN_SUN_ALT_DEG) { snprintf(autoNote, sizeof(autoNote), "Waiting for the Sun to be %.0f\xC2\xB0 up (now %.0f\xC2\xB0).", MIN_SUN_ALT_DEG, s.altDeg); return; }
  autoNote[0] = 0;
  const int woke = lastSun.found ? -1 : mountWokeAtHome();  // a GoTo would follow: only from a position the mount knows
  if (woke >= 0) {
    autoSkip = true;
    char b[160];
    snprintf(b, sizeof(b), "Didn't start by itself: the mount says it's at home, but it was following the Sun %d min ago. "
             "If it really is at home, press Find the Sun.", woke);
    stopFinder(b);
    return;
  }
  logMsg("Start by itself: the mount is connected and the Sun is up.");
  startFinder();
}

// ---------------- Slews and pulses ----------------
static double wrapRa(double h) { h = fmod(h, 24.0); return h < 0 ? h + 24 : h; }

static bool slewTo(double raH, double decD) {
  decD = constrain(decD, -89.0, 89.0);
  pr.tRa = wrapRa(raH);
  pr.tDec = decD;
  pr.landCheck = false;
  char p[80];
  snprintf(p, sizeof(p), "RightAscension=%.6f&Declination=%.5f", wrapRa(raH), decD);
  if (airMode() ? !airSlew(wrapRa(raH), decD) : !alpacaCall("PUT", "slewtocoordinatesasync", p, 5000)) return false;
  pr.slewing = true;
  pr.slewStart = pr.nextPoll = millis();
  pr.settleUntil = 0;
  jumpReset();
  return true;
}

static bool findNext();

// Polls a slew. Returns true once it has ended and the mount has settled.
static bool slewDone() {
  const uint32_t now = millis();
  if (pr.slewing) {
    if ((int32_t)(now - pr.nextPoll) < 0) return false;
    pr.nextPoll = now + 400;
    bool s = true;
    if (airMode()) {
      const int m = airMovingNow();
      if (m < 0) { logMsg("ASIAIR mode: %s", al.err); return false; }
      s = m == 1 || now - pr.slewStart < 3000;  // the ASIAIR may not show the slew at once
    } else if (!getBool("slewing", &s)) { logMsg("PC mode: %s", al.err); return false; }
    if (s && now - pr.slewStart < SLEW_TIMEOUT_MS) return false;
    if (s) { if (airMode()) airAbort(); else alPut("abortslew", nullptr); logMsg("Slew took too long: aborted."); }
    pr.slewing = false;
    pr.landCheck = !s;
    pr.settleUntil = now + SLEW_SETTLE_MS;
    return false;
  }
  if ((int32_t)(now - pr.settleUntil) < 0) return false;
  if (pr.landCheck) {  // checked once settled: some drivers say the slew has ended a little before the mount stops
    pr.landCheck = false;
    double ra, dec;
    if (readPointing(&ra, &dec)) {
      const double dRa = (fmod(ra - pr.tRa + 36.0, 24.0) - 12.0) * 15.0 * max(0.05, cos(dec * M_PI / 180));
      const double off = hypot(dRa, dec - pr.tDec);
      if (off > SLEW_LAND_MAX_DEG) {
        logMsg("The mount reports RA %.3f h, Dec %.2f deg: %.1f deg from where it was sent (RA %.3f h, Dec %.2f deg).", ra, dec, off,
               pr.tRa, pr.tDec);
        // A search point the mount won't go to (below its horizon limit, say: 11 Dec 2026, the Sun 10 deg up and the
        // ASIAIR staying put for a point 3 deg up) is skipped; the search carries on with the next one.
        if (pr.step == PcStep::FIND && pr.spiral > 0) {
          logMsg("Search point %d skipped: the mount didn't go there (below its horizon or altitude limit?).", pr.spiral);
          pr.spiral++;
          if (!findNext())
            stopFinderf("%s not found within 20 deg. Check the mount is level and faces north, and its site and time.", bodyUc());
          return false;
        }
        stopFinder("Slew failed: the mount didn't go where it was sent. Is that below its horizon or altitude limit? "
                   "Otherwise check its driver is connected and accepting commands (disconnect and reconnect it), then try again.");
        return false;
      }
    }
  }
  return true;
}

static bool readPointing(double* ra, double* dec) {
  if (airMode()) return airPointing(ra, dec);
  return getNum("rightascension", ra) && getNum("declination", dec);
}

// Heat (12 Dec 2026, closed case, room 23 deg C, chip 69 deg C before): WiFi power saving saved about 15 deg C, frames on
// demand about 5, both 18 (51 deg C).
// Frames on demand, always (see camRelax in Camera.ino): a fresh frame when the finder measures, about three a second while
// the live view is open, otherwise one every 3 s.
// WiFi power saving when idle or holding steadily: replies come up to a few tenths of a second later (ASIAIR moves are
// timed from the send, so they aren't longer). Off while finding, calibrating, first centring or checking the main
// camera (speed matters there), and with the SolarFinder WiFi on (a hotspot can't sleep).
void camRelaxUpdate() {
  camRelax = heatCam >= 0 ? heatCam == 1 : true;
  const bool steady = mode == Mode::IDLE || (mode == Mode::CENTRING && centredCount >= 2 && !pr.slewing);
  static bool psOn = false;
  const bool ps = heatPs >= 0 ? heatPs == 1 : steady && !mcBusy() && !apIsOn && WiFi.status() == WL_CONNECTED;
  if (ps != psOn) { psOn = ps; WiFi.setSleep(ps); }
}

// Stop puts the mount's tracking rate back to what it was before the finder set Solar (see airTrackSolar).
static const char* const RATE_NAMES[] = {"Sidereal", "Lunar", "Solar", "King"};
void pcTrackRestore() {
  if (airMode()) { airTrackRestore(); return; }
  if (pcPrevRate < 0) return;
  const int r = pcPrevRate;
  pcPrevRate = -1;
  char p[24];
  snprintf(p, sizeof(p), "TrackingRate=%d", r);
  if (alPut("trackingrate", p)) logMsg("Mount tracking put back to %s.", RATE_NAMES[r & 3]);
  else logMsg("Couldn't put the mount's tracking back to %s (%s): set it in its driver before imaging.", RATE_NAMES[r & 3], al.err);
}

// ---------------- Following the Sun, remembered over a power cut ----------------
// A mount without absolute encoders (an HEQ5 with EQMOD, say) wakes from a power cut believing it's at home, wherever
// it points. A GoTo by itself from there, with the Sun behind cloud, would go somewhere wrong, maybe into the pier
// (8 Dec 2026). So while holding, the finder notes on its flash when it last followed the Sun (every 5 min). If Start
// by itself is about to slew within 30 min of that, the Sun isn't in view and the mount says it's at home or parked, it
// doesn't: the page says why. Find the Sun overrides it (the user has checked the mount really is at home). Stop
// clears the note. (AM mounts keep their position through a power cut, so they don't say home.)
static const uint32_t FOLLOW_EVERY_MS = 300000, FOLLOW_WINDOW_S = 1800;
static uint32_t followT = 0, followSavedMs = 0;  // unix s of the last note (0: none); when it was written
static bool followSaved = false;
static void followSave(uint32_t t) { followT = t; prefs.begin("solarfinder", false); prefs.putUInt("followt", t); prefs.end(); }
void followLoad() { prefs.begin("solarfinder", true); followT = prefs.getUInt("followt", 0); prefs.end(); }
void followClear() { if (followT) followSave(0); followSaved = false; }
void followUpdate() {
  if (mode != Mode::CENTRING || centredCount < 2 || findBody != SkyBody::SUN) return;  // the Sun only
  const uint32_t now = millis();
  if (followSaved && now - followSavedMs < FOLLOW_EVERY_MS) return;
  const double u = utcNow();
  if (u < 0) return;
  followSaved = true; followSavedMs = now;
  followSave((uint32_t)u);
}
// Start by itself: true if the mount may have lost power while following the Sun (see above).
static int mountWokeAtHome() {  // minutes since it last followed the Sun, or -1
  if (!followT) return -1;
  const double u = utcNow();
  if (u < 0 || u - followT > FOLLOW_WINDOW_S || u < followT - 600.0) return -1;
  double ra, dec;
  bool parked = false;
  const bool home = readPointing(&ra, &dec) && fabs(dec) > 88.5;
  if (!airMode()) getBool("atpark", &parked);
  if (!home && !parked) return -1;
  logMsg("The mount says it's %s (Dec %.1f), but the finder was following the Sun %.0f min ago: it may have lost power "
         "while pointing elsewhere.", parked ? "parked" : "at home", dec, (u - followT) / 60);
  return (int)max(1.0, (u - followT) / 60 + 0.5);
}

// Direction to Alpaca GuideDirections: 0 north, 1 south, 2 east, 3 west.
static int alpacaDir(Dir d) {
  switch (d) {
    case Dir::RA_PLUS: return 3;   // west
    case Dir::RA_MINUS: return 2;  // east
    case Dir::DEC_PLUS: return 0;  // north
    default: return 1;             // south
  }
}

// A MoveAxis move like a guide pulse, at PC_MOVEAXIS_X, stopped by pcService(). dir: 0 N, 1 S, 2 E, 3 W.
static bool axMove(int dir, uint32_t ms) {
  const bool ns = dir < 2;
  const bool plus = (dir == 0 || dir == 2) == ((ns ? axSgnN : axSgnE) > 0);
  const int axis = ns ? 1 : 0;
  if (axAxis >= 0 && axAxis != axis) axStop();
  char p[48];
  snprintf(p, sizeof(p), "Axis=%d&Rate=%.6f", axis, (plus ? 1 : -1) * PC_MOVEAXIS_X * 15.041 / 3600.0);
  if (!alPut("moveaxis", p)) return false;
  axAxis = axis;
  axUntil = millis() + ms;
  return true;
}

static void axStop() {
  if (axAxis < 0) return;
  char p[24];
  snprintf(p, sizeof(p), "Axis=%d&Rate=0", axAxis);
  axAxis = -1;
  if (!alPut("moveaxis", p)) logMsg("PC mode: couldn't stop the MoveAxis move: %s", al.err);
}

static bool sendPulse(int dir, uint32_t ms) {
  char p[48];
  snprintf(p, sizeof(p), "Direction=%d&Duration=%lu", dir, (unsigned long)ms);
  if (airMode()) { if (!airMove(dir, ms)) return false; }  // a timed move, stopped by airService()
  else if (al.moveAxis) { if (!axMove(dir, ms)) return false; }  // a MoveAxis move, stopped by pcService()
  else {
    int d = dir;  // the way the pulse check found each direction really goes
    if (d < 2 && al.plsSgnN < 0) d ^= 1;
    if (d >= 2 && al.plsSgnE < 0) d ^= 1;
    snprintf(p, sizeof(p), "Direction=%d&Duration=%lu", d, (unsigned long)ms);
    if (!alpacaCall("PUT", "pulseguide", p, ms + 3000)) return false;  // some drivers only reply once it's done
  }
  pr.pulseUntil = millis() + ms + 300;  // drivers guide in the background a little past the pulse (OmniSim: ~150 ms)
  return true;
}

// A guide pulse in PC mode. RA and DEC go one after the other (not all drivers take both at once).
bool pcPulse(Dir d, uint32_t ms) {
  ms = min(ms, PC_MAX_PULSE_MS);
  if ((int32_t)(pr.pulseUntil - millis()) > 0) { pr.pendDir = alpacaDir(d); pr.pendMs = ms; return true; }
  return sendPulse(alpacaDir(d), ms);
}

// True while a pulse, a queued pulse or a centring slew is still running.
bool pcBusy() {
  pcService();
  if (pr.step == PcStep::CENTRE) {
    if (!slewDone()) return true;
    pr.step = PcStep::NONE;
    return false;
  }
  if ((int32_t)(pr.pulseUntil - millis()) > 0) return true;
  if (pr.pendDir >= 0) {
    const int d = pr.pendDir;
    pr.pendDir = -1;
    if (sendPulse(d, pr.pendMs)) return true;
    logMsg("PC mode pulse failed: %s", al.err);
  }
  return false;
}

void pcStop() {
  pr.pendDir = -1;
  pr.pulseUntil = 0;
  if (airMode()) {
    airAbort();  // always: a timed move may be running
    pr.slewing = false;
  } else if (pr.slewing || pr.step != PcStep::NONE || axAxis >= 0 || al.moveAxis) {
    if (al.port && (axAxis >= 0 || al.moveAxis)) { alPut("moveaxis", "Axis=0&Rate=0"); alPut("moveaxis", "Axis=1&Rate=0"); }
    axAxis = -1;
    if (al.port) alPut("abortslew", nullptr);  // even if the last request failed: the mount may still be moving
    pr.slewing = false;
  }
  pr.step = PcStep::NONE;
}

// A centring error too big for pulses: one slew by the offset, using the calibration's
// px-per-arcsec vectors. Returns false if it couldn't (then the caller pulses instead).
bool pcCentreSlew(float ex, float ey) {
  const float det = cal.eX * cal.nY - cal.nX * cal.eY;
  if (fabsf(det) < 1e-9f) return false;
  const double eastAs = (ex * cal.nY - cal.nX * ey) / det;   // arcsec of pointing east
  const double northAs = (cal.eX * ey - ex * cal.eY) / det;  // arcsec of pointing north
  double ra, dec;
  if (!readPointing(&ra, &dec)) { logMsg("PC mode: %s", al.err); return false; }
  const double cd = max(0.05, cos(dec * M_PI / 180));
  // A bad calibration can ask for a far longer slew than the Sun is away (22 Dec 2026: 14.6 deg for 6).
  const double far = sqrt(eastAs * eastAs + northAs * northAs), away = sqrtf(ex * ex + ey * ey) * arcsecPerPx();
  if (far > 3600 && far > 1.6 * away) {
    logMsg("Not slewing %.1f deg: the Sun is only about %.1f deg away. The calibration is wrong: calibrate again.", far / 3600, away / 3600);
    return false;
  }
  if (!slewTo(ra + eastAs / 3600.0 / 15.0 / cd, dec + northAs / 3600.0)) { logMsg("PC mode slew failed: %s", al.err); return false; }
  pr.step = PcStep::CENTRE;
  logMsg("Error %.1f px: slewing %.1f' east, %.1f' north", sqrtf(ex * ex + ey * ey), eastAs / 60, northAs / 60);
  return true;
}

// Nudge from the web page (first-time setup in PC mode): a small slew by arcmin. dir 0 N, 1 S, 2 E, 3 W.
void pcNudge(int dir, float arcmin) {
  if (!al.open && !pcOpen()) { logMsg("Nudge: %s", al.err); return; }
  if (pr.slewing) { logMsg("Nudge: still moving"); return; }
  double ra, dec;
  if (!readPointing(&ra, &dec)) { logMsg("Nudge: %s", al.err); return; }
  const double deg = arcmin / 60.0, cd = max(0.05, cos(dec * M_PI / 180));
  if (dir == 0) dec += deg;
  else if (dir == 1) dec -= deg;
  else ra += (dir == 2 ? 1 : -1) * deg / 15.0 / cd;
  if (!slewTo(ra, dec)) { logMsg("Nudge: %s", al.err); return; }
  pr.slewing = false;  // not followed by the finder's own steps; the mount just moves
  airOwnMove();
  logMsg("Nudged %.0f' %s", arcmin, dir == 0 ? "north" : dir == 1 ? "south" : dir == 2 ? "east" : "west");
}

// ---------------- Find ----------------
// Square spiral round the sun: index 0 is the sun itself, then rings of 8, 16, 24 positions.
static bool spiralOffset(int k, int* i, int* j) {
  if (k == 0) { *i = *j = 0; return true; }
  for (int r = 1; r <= FIND_RINGS; r++) {
    if (k > 8 * r) { k -= 8 * r; continue; }
    k--;  // 0 .. 8r-1 round the ring
    const int side = k / (2 * r), pos = k % (2 * r);
    switch (side) {
      case 0: *i = r;           *j = -r + 1 + pos; break;  // right side, going up
      case 1: *i = r - 1 - pos; *j = r;            break;  // top, going left
      case 2: *i = -r;          *j = r - 1 - pos;  break;  // left side, going down
      default: *i = -r + 1 + pos; *j = -r;         break;  // bottom, going right
    }
    return true;
  }
  return false;
}
int pcSpiralTotal() { return 1 + 4 * FIND_RINGS * (FIND_RINGS + 1); }
int pcSpiralIndex() { return pr.spiral; }

// Slews to the next spiral position that is above the horizon. False when the spiral is used up.
static bool findNext() {
  const double u = utcNow();
  // The Moon moves about 0.5 deg an hour against the sky: search round where it is now.
  if (findBody != SkyBody::SUN && u > 0) {
    const SkyBodyPos b = skyBodyPosition(findBody, u, al.lat, al.lon, al.eqSys == 2);
    pr.bodyRa = b.raHours;
    pr.bodyDec = b.decDeg;
  }
  const float minAlt = findBody == SkyBody::SUN ? MIN_SUN_ALT_DEG : NIGHT_MIN_ALT_DEG;
  while (pr.spiral < pcSpiralTotal()) {
    int i, j;
    spiralOffset(pr.spiral, &i, &j);
    const double dec = constrain(pr.bodyDec + j * FIND_STEP_DEG, -89.0, 89.0);
    const double ra = pr.bodyRa + i * FIND_STEP_DEG / 15.0 / max(0.1, cos(dec * M_PI / 180));
    // Points near the horizon are left out (no Sun there, and the mount may refuse them: 11 Dec 2026).
    if (pr.spiral && u > 0 && altitudeOf(wrapRa(ra), dec, u, al.lat, al.lon) < minAlt) {
      if (!pr.lowSaid) { logMsg("Search: leaving out points below %.0f deg (the horizon).", minAlt); pr.lowSaid = true; }
      pr.spiral++;
      continue;
    }
    if (slewTo(ra, dec)) {
      if (pr.spiral) logMsg("Searching %d/%d", pr.spiral, pcSpiralTotal() - 1);
      return true;
    }
    logMsg("Slew refused (%s): next search position", al.err);
    pr.spiral++;
  }
  return false;
}

// Find: slew to where the sun should be, search if it isn't there, then calibrate or centre.
// The mount link is open, or opens now.
bool pcLinked() { return al.open || pcOpen(); }

// The scope is on the other side of the mount from the saved calibration (a flip since then).
bool pcSideChanged() {
  if (!al.canPier || cal.pier < 0) return false;
  const int p = pierSide();
  return p >= 0 && p != cal.pier;
}

static void pcFindNight();  // below
void pcFind() {
  if (findBody != SkyBody::SUN) { pcFindNight(); return; }
  if (!pcOpen()) { stopFinder("Can't find the sun: PC mode not connected."); logMsg("  %s", al.err); return; }
  const double u = utcNow();
  if (u < 0) { stopFinder("Can't find the sun: no time from the PC (or open the web page on the phone)."); return; }
  const SunPos s = sunPosition(u, al.lat, al.lon, al.eqSys == 2);
  if (s.altDeg < MIN_SUN_ALT_DEG) {
    char b[100];
    snprintf(b, sizeof(b), "The sun is too low (%.1f deg). Check the mount's site and the PC's clock.", s.altDeg);
    stopFinder(b);
    return;
  }
  if (airMode() && al.canPier) {
    // About to cross: a flip would come in the middle of calibrating (5 min or so). From the Sun, not the pointing.
    double ra, dec, lst; int p; bool m;
    if (airInfo(&ra, &dec, &p, &m, &lst) && lst >= 0) {
      const double past = (fmod(lst - s.raHours + 36.0, 24.0) - 12.0) * 60.0;  // minutes
      if (past > -8 && past < 1) {
        char b[110];
        snprintf(b, sizeof(b), "The Sun is about to cross the meridian: press Find the Sun again in %.0f minutes.", ceil(1 - past) + 1);
        stopFinder(b);
        return;
      }
    }
  }
  bool parked = false;
  if (airMode()) {
    airTrackSolar();
  } else {
    if (getBool("atpark", &parked) && parked) {
      logMsg("Unparking the mount");
      if (!alpacaCall("PUT", "unpark", nullptr, 30000)) { stopFinder("Can't unpark the mount."); logMsg("  %s", al.err); return; }
    }
    if (!alPut("tracking", "Tracking=True")) logMsg("Couldn't turn tracking on: %s", al.err);
    if (al.canSolar) {
      double r;
      if (pcPrevRate < 0) pcPrevRate = getNum("trackingrate", &r) && r != 2 ? (int)r : 0;  // 0 sidereal
      if (!alPut("trackingrate", "TrackingRate=2")) logMsg("Couldn't set the solar rate: %s", al.err);
    }
  }
  pr = PcRun();
  pr.bodyRa = s.raHours;
  pr.bodyDec = s.decDeg;
  pr.step = PcStep::FIND;
  mode = Mode::FINDING;
  logMsg("Slewing to the sun: RA %.3f h, Dec %.2f, altitude %.0f deg. Main scope filter on!", s.raHours, s.decDeg, s.altDeg);
  if (!findNext()) stopFinder(airMode() ? "The mount refused to slew to the sun (parked? unpark it in the ASIAIR app)."
                                         : "The mount refused to slew to the sun.");
}

// Find for a night body (the Moon add-on): the same slew and search, with the night rule first (SkyBody.h: night
// moves on, the Sun 20 deg or more away, the body 10 deg or more up) and Lunar tracking where the mount has it
// (without it, Sidereal: the corrections keep up with the Moon's 0.5 deg an hour).
static void pcFindNight() {
  const char* name = bodyThe();  // "the Moon", "Mars"
  char b[160];
  if (!pcOpen()) { snprintf(b, sizeof(b), "Can't find %s: PC mode not connected.", name); stopFinder(b); logMsg("  %s", al.err); return; }
  const double u = utcNow();
  if (u < 0) { snprintf(b, sizeof(b), "Can't find %s: no time from the PC (or open the web page on the phone).", name); stopFinder(b); return; }
  const SkyBodyPos p = skyBodyPosition(findBody, u, al.lat, al.lon, al.eqSys == 2);
  if (const char* why = nightRefusal(findBody, p, nightMoves, b, sizeof(b))) { stopFinder(why); return; }
  findBodyDiamAs = p.diamArcsec;
  if (airMode() && al.canPier) {  // about to cross the meridian: a flip would come in the middle of calibrating (as for the Sun)
    double ra, dec, lst; int side; bool m;
    if (airInfo(&ra, &dec, &side, &m, &lst) && lst >= 0) {
      const double past = (fmod(lst - p.raHours + 36.0, 24.0) - 12.0) * 60.0;  // minutes
      if (past > -8 && past < 1) {
        snprintf(b, sizeof(b), "%s is about to cross the meridian: press Find again in %.0f minutes.", bodyTheUc(), ceil(1 - past) + 1);
        stopFinder(b);
        return;
      }
    }
  }
  const int rate = skyBodyAlpacaRate(findBody);
  if (airMode()) {
    airTrackSet(skyBodyAirRate(findBody));
  } else {
    bool parked = false;
    if (getBool("atpark", &parked) && parked) {
      logMsg("Unparking the mount");
      if (!alpacaCall("PUT", "unpark", nullptr, 30000)) { stopFinder("Can't unpark the mount."); logMsg("  %s", al.err); return; }
    }
    if (!alPut("tracking", "Tracking=True")) logMsg("Couldn't turn tracking on: %s", al.err);
    const bool can = rate == 1 ? al.canLunar : rate == 0;
    if (can) {
      double r;
      if (pcPrevRate < 0) pcPrevRate = getNum("trackingrate", &r) && r != rate && r != 2 ? (int)r : 0;  // never back to Solar
      char q[24];
      snprintf(q, sizeof(q), "TrackingRate=%d", rate);
      if (!alPut("trackingrate", q)) logMsg("Couldn't set the %s rate: %s", skyBodyAirRate(findBody), al.err);
    } else {
      logMsg("The mount has no %s rate: tracking at its own rate, the finder's corrections keep up.", skyBodyAirRate(findBody));
    }
  }
  pr = PcRun();
  pr.bodyRa = p.raHours;
  pr.bodyDec = p.decDeg;
  pr.step = PcStep::FIND;
  mode = Mode::FINDING;
  logMsg("Slewing to %s: RA %.3f h, Dec %.2f, altitude %.0f deg, %.0f%% lit, %.0f deg from the Sun. Finder's solar film off.",
         name, p.raHours, p.decDeg, p.altDeg, p.illum * 100, p.sunSepDeg);
  if (!findNext()) {
    snprintf(b, sizeof(b), "The mount refused to slew to %s.", name);
    stopFinder(b);
  }
}

// The Sun's altitude now from the mount's site (PC modes), or 90 (taken as day) when the site or time isn't known.
double sunAltNow() {
  const double u = utcNow();
  if (u < 0 || (al.lat == 0 && al.lon == 0)) return 90;
  return sunPosition(u, al.lat, al.lon, false).altDeg;
}

// A planet: the known stars round it as pixel offsets from it, through the calibration's east and north vectors
// (cal.eX/eY, nX/nY: pixels per arcsec of the mount moving east / north; a star east of the planet shows where the
// planet would with the mount moved west). Every 5 s while finding or centring a planet.
void planetStarsUpdate() {
  static uint32_t last = 0;
  if (!isPlanet(findBody) || mode == Mode::IDLE) return;
  if (!cal.valid) { planetStarsN = 0; return; }
  if (planetStarsN > 0 && millis() - last < 5000) return;
  last = millis();
  const double u = utcNow();
  if (u < 0) return;
  pcFieldRotate();  // alt-az: the calibration as it is now
  const SkyBodyPos p = skyBodyPosition(findBody, u, al.lat, al.lon, al.eqSys == 2);
  StarNear st[PLANET_STARS_MAX];
  const double radius = hypot(frameW, frameH) * arcsecPerPx() / 3600.0;  // a whole frame from the planet, any way
  const int n = starsNear(p.raHours, p.decDeg, radius, u, al.eqSys == 2, 4.5f, st, PLANET_STARS_MAX);
  const float flip = cal.pier >= 0 && pierSide() >= 0 && cal.pier != pierSide() ? -1.0f : 1.0f;  // the other side of the pier
  const double cd = cos(p.decDeg * M_PI / 180);
  for (int i = 0; i < n; i++) {
    const double de = (fmod(st[i].raHours - p.raHours + 36.0, 24.0) - 12.0) * 15 * 3600 * cd, dn = (st[i].decDeg - p.decDeg) * 3600;
    planetStarOff[2 * i] = -flip * (float)(cal.eX * de + cal.nX * dn);
    planetStarOff[2 * i + 1] = -flip * (float)(cal.eY * de + cal.nY * dn);
  }
  planetStarsN = n;
}

// A planet centred on the target: stop there with Sidereal tracking left on (nothing to put back), for the main
// camera to capture. Planets aren't held: at about 1' a pixel they are a single pixel (see the plan).
void planetCentred() {
  pcPrevRate = -1;
  if (airMode()) airTrackKeep();
  stopFinderf("%s centred: start capturing. Tracking left at Sidereal.", bodyUc());
}

// ---------------- Calibration by test slews ----------------
// One pass: note where the Sun is, slew 0.5 deg north, look, slew 0.5 deg east, look.
static void calStart() {
  SunResult s = captureAndAnalyse(true);
  if (!s.found) { stopFinderf("Can't calibrate: no %s in view.", bodyLc()); return; }
  if (!readPointing(&pr.ra0, &pr.dec0)) { stopFinder("Can't calibrate: can't read where the mount points."); logMsg("  %s", al.err); return; }
  pr.x0 = s.x;
  pr.y0 = s.y;
  pr.sgnN = pr.sgnE = 1;
  // Just past the meridian, a test slew east would cross back over it and could swing the mount to the other side.
  if (airMode() && al.canPier) {
    const float past = airPastMeridian();
    if (past > -0.1f && past < CAL_SLEW_DEG * 2) pr.sgnE = -1;
  }
  pr.step = PcStep::CAL_N;
  mode = Mode::CALIBRATING;
  logMsg(pr.secondPass ? "Calibrating again from the middle of the view" : "Calibrating with test slews of %.1f deg (north, then %s)", CAL_SLEW_DEG, pr.sgnE > 0 ? "east" : "west");
  if (!slewTo(pr.ra0, pr.dec0 + CAL_SLEW_DEG)) { stopFinder("Calibration slew refused."); logMsg("  %s", al.err); }
}

void pcBeginCal(bool thenCentre) {
  if (!al.open && !pcOpen()) { stopFinder("Can't calibrate: PC mode not connected."); logMsg("  %s", al.err); return; }
  pr.thenCentre = thenCentre;
  if (thenCentre) mcNewRun();  // after a meridian flip the main camera's middle is somewhere else in the finder
  pr.secondPass = pr.movesDone = false;
  calStart();
}

static void calSlewE() {
  const double cd = max(0.05, cos(pr.dec0 * M_PI / 180));
  if (!slewTo(pr.ra0 + pr.sgnE * CAL_SLEW_DEG / 15.0 / cd, pr.dec0)) { stopFinder("Calibration slew refused."); logMsg("  %s", al.err); }
}

// Partly out of the frame, the disc's measured centre shifts: a calibration measured there is skewed.
static bool nearEdge(float x, float y) {
  const float m = expectedDiamPx() + 3;
  return x < m || y < m || x > frameW - 1 - m || y > frameH - 1 - m;
}

// Pulse rates from the guide rates (Alpaca) or the measured move speeds (ASIAIR).
// RA+ (west) moves the pointing west = minus east, at the RA rate on the sky.
static void calSetRates() {
  const float cd = max(0.05, cos(pr.dec0 * M_PI / 180));
  const bool ax = !airMode() && al.moveAxis && al.grRaW > 0;  // MoveAxis: east and west measured apart
  const float raAs = (ax ? al.grRaW : al.grRa) * 3600 * cd, decAs = al.grDec * 3600;
  cal.raX = -cal.eX * raAs; cal.raY = -cal.eY * raAs;
  cal.decX = cal.nX * decAs; cal.decY = cal.nY * decAs;
  cal.raMinusRate = ax ? sqrtf(cal.eX * cal.eX + cal.eY * cal.eY) * al.grRa * 3600 * cd : sqrtf(cal.raX * cal.raX + cal.raY * cal.raY);
  cal.decMinusRate = sqrtf(cal.decX * cal.decX + cal.decY * cal.decY);
}

static void pcCalDone() {
  calHalf = false;
  saveCalibration();
  pr.step = PcStep::NONE;
  pr.lastPierCheck = millis();
  logMsg("Calibration saved (side of pier %s).", cal.pier == 0 ? "east" : cal.pier == 1 ? "west" : "unknown");
  if (pr.thenCentre) beginCentring();
  else if (!targetSet()) stopFinder("Calibration saved. First-time setup: press Find the Sun.");
  else stopFinder("Calibration saved.");
}

// A slew that puts the Sun on the target (or the middle), as part of calibrating.
static void calCentre(float x, float y) {
  if (!pcCentreSlew(targetX() - x, targetY() - y)) { stopFinderf("Calibration: couldn't slew the %s to the middle.", bodyUc()); return; }
  pr.step = PcStep::CAL_CENTRE;
}

// After the two test slews: which way north and east move the Sun in the picture.
static void pcCalVectors(float xE, float yE) {
  const float as = CAL_SLEW_DEG * 3600;
  const float nX = (pr.xN - pr.x0) / (pr.sgnN * as), nY = (pr.yN - pr.y0) / (pr.sgnN * as);
  const float eX = (xE - pr.x0) / (pr.sgnE * as), eY = (yE - pr.y0) / (pr.sgnE * as);
  const float nLen = sqrtf(nX * nX + nY * nY) * as, eLen = sqrtf(eX * eX + eY * eY) * as;  // px per test slew
  const float expect = as / arcsecPerPx();
  if (nLen < expect * 0.3f || eLen < expect * 0.3f) {
    logMsg("Test slews moved %s %.1f px (N) and %.1f px (E); expected %.1f px", bodyThe(), nLen, eLen, expect);
    stopFinderf("Calibration failed: %s hardly moved. Is the finder on the scope, and the mount moving?", bodyThe());
    return;
  }
  const bool edge = nearEdge(pr.x0, pr.y0) || nearEdge(pr.xN, pr.yN) || nearEdge(xE, yE);
  const float cosA = (nX * eX + nY * eY) / (nLen / as) / (eLen / as);
  const float angle = acosf(constrain(fabsf(cosA), 0.0f, 1.0f)) * 180.0f / (float)M_PI;
  logMsg("Test slews moved %s %.1f px (N) and %.1f px (E), axes %.0f deg apart; expected %.1f px", bodyThe(), nLen, eLen, angle, expect);
  if (angle < 45) { stopFinderf("Calibration failed: north and east moved %s the same way.", bodyThe()); return; }
  cal = Calibration();
  cal.frameW = frameW;
  cal.drive = pc.drive;
  cal.eX = eX; cal.eY = eY; cal.nX = nX; cal.nY = nY;
  if (edge && !pr.secondPass) {  // measured short at the edge: keep the directions, take the scale from the lens
    const float kE = expect / eLen, kN = expect / nLen;
    cal.eX *= kE; cal.eY *= kE; cal.nX *= kN; cal.nY *= kN;
  }
  calSetRates();
  calQ = pcAltaz() ? fieldQ() : NAN;
  if (pcAltaz() && isnan(calQ)) { stopFinder("Calibration failed: no time from the mount (or the phone) for the field rotation."); return; }
  cal.pier = (int8_t)pierSide();
  cal.valid = true;
  calHalf = true;  // until the moves are measured: a run that stops here calibrates again next time
  pr.recalAfterCentre = edge && !pr.secondPass;
  if (pr.recalAfterCentre) {
    logMsg("The %s was near the edge of the view: centring it, then calibrating again.", bodyUc());
    pr.secondPass = true;
    calCentre(xE, yE);
    return;
  }
  // From the middle: ASIAIR test moves; in PC mode the pulse check (once a connection), and MoveAxis test moves.
  if (!pr.movesDone && (airMode() || !al.holdKnown || al.moveAxis || al.holdPier != cal.pier)) { calCentre(xE, yE); return; }
  pcCalDone();
}

// A test move (ASIAIR: east, then north; PC mode with MoveAxis: east, west, north) from where the Sun is now,
// until it has moved a few px. dir: 0 N, 2 E, 3 W.
static void testMove(int dir, float x, float y) {
  pr.mx0 = x;
  pr.my0 = y;
  const bool ok = airMode() ? airMove(dir, AIR_CAL_MOVE_MAX_MS) : axMove(dir, AIR_CAL_MOVE_MAX_MS);
  if (!ok) { stopFinder(airMode() ? "Calibration: the ASIAIR refused the test move." : "Calibration: the driver refused MoveAxis."); logMsg("  %s", al.err); return; }
  pr.moveStart = millis();
  pr.moveMs = AIR_CAL_MOVE_MAX_MS;
  pr.fitN = pr.fitT = pr.fitA = pr.fitTT = pr.fitTA = 0;
  pr.fitX = pr.fitY = pr.fitTX = pr.fitTY = 0;
  pr.step = dir == 0 ? PcStep::CAL_MOVE_N : dir == 3 ? PcStep::CAL_MOVE_W : PcStep::CAL_MOVE_E;
  pr.testing = true;
  pr.slewing = false;
  pr.settleUntil = pr.moveStart + AIR_CAL_MOVE_MAX_MS + SLEW_SETTLE_MS;
  jumpReset();
}

// PC mode: chained guide pulses east, to see whether pulses move the mount at all.
static void useMoveAxis(const char* why, float x, float y) {
  if (!al.canMoveAxis) {
    cal.valid = false;  // it can't hold with this calibration
    stopFinderf("This mount's driver can't guide (no guide pulses or MoveAxis): the finder can't hold the %s.", bodyUc());
    return;
  }
  logMsg("%s: holding with MoveAxis (timed moves) instead.", why);
  al.holdKnown = true;
  al.moveAxis = true;
  testMove(2, x, y);
}

static void pulseCheck(float x, float y, int dir) {
  if (!al.canPulse) { useMoveAxis("The driver can't pulse guide", x, y); return; }
  pr.chkDir = dir;
  if (dir == 2) al.plsSgnE = al.plsSgnN = 1;  // measured afresh
  pr.mx0 = x;
  pr.my0 = y;
  pr.moveStart = millis();
  pr.moveMs = PC_PULSE_TEST_MAX_MS;
  pr.fitN = pr.fitT = pr.fitA = pr.fitTT = pr.fitTA = 0;
  pr.step = PcStep::CAL_PULSE;
  pr.testing = true;
  al.moveAxis = false;  // the check itself uses guide pulses
  pr.slewing = false;
  pr.pulseUntil = 0;
  pr.settleUntil = pr.moveStart + PC_PULSE_TEST_MAX_MS + SLEW_SETTLE_MS;
  logMsg("Checking that guide pulses %s move the mount (up to %lu s)", dir == 2 ? "east" : "north",
         (unsigned long)(PC_PULSE_TEST_MAX_MS / 1000));
  jumpReset();
}

static void endTest() {
  if (airMode()) airStopMove();
  else axStop();
  pr.testing = false;
  pr.moveMs = millis() - pr.moveStart;
  pr.settleUntil = millis() + SLEW_SETTLE_MS;
}

static void saveHold() {
  prefs.begin("solarfinder", false);
  prefs.putInt("pchold", (al.moveAxis ? 1 : 0) | (axSgnE < 0 ? 2 : 0) | (axSgnN < 0 ? 4 : 0) | (al.plsSgnE < 0 ? 8 : 0) |
                             (al.plsSgnN < 0 ? 16 : 0));
  prefs.end();
}

// How far the pointing went along a calibration direction (arcsec), from how the Sun moved (px).
static float alongPx(float dx, float dy, float vx, float vy) {
  const float l2 = vx * vx + vy * vy;
  return l2 > 0 ? (dx * vx + dy * vy) / l2 : 0;
}

// ---------------- Per-loop update for FINDING and PC calibration ----------------
void pcUpdate() {
  pcService();
  // ASIAIR test move: watch every frame, and stop once the Sun has moved far enough to measure well.
  const bool moveStep = pr.step == PcStep::CAL_MOVE_E || pr.step == PcStep::CAL_MOVE_W || pr.step == PcStep::CAL_MOVE_N;
  if (pr.testing && (moveStep || pr.step == PcStep::CAL_PULSE)) {
    const bool pulse = pr.step == PcStep::CAL_PULSE;
    if (pulse && (int32_t)(pr.pulseUntil - millis()) <= 0 && millis() - pr.moveStart < PC_PULSE_TEST_MAX_MS &&
        !sendPulse(pr.chkDir, PC_MAX_PULSE_MS)) {
      // EQMOD set to guide through the ST-4 port, for example: refuses ASCOM pulses.
      logMsg("The driver refused a guide pulse: %s", al.err);
      pr.testing = false;
      useMoveAxis("Guide pulses refused", pr.mx0, pr.my0);
      return;
    }
    const bool running = pulse ? millis() - pr.moveStart < PC_PULSE_TEST_MAX_MS : (airMode() ? airIsMoving() : axAxis >= 0);
    const SunResult m = captureAndAnalyse(false);
    const float t = (millis() - pr.moveStart) / 1000.0f;
    if (m.found && t > 0.5f) {  // after the start-up, where the position goes in a straight line
      const bool north = pr.step == PcStep::CAL_MOVE_N || (pulse && pr.chkDir == 0);
      const float a = alongPx(m.x - pr.mx0, m.y - pr.my0, north ? cal.nX : cal.eX, north ? cal.nY : cal.eY);
      pr.fitN++; pr.fitT += t; pr.fitA += a; pr.fitTT += t * t; pr.fitTA += t * a;
      const float dx = m.x - pr.mx0, dy = m.y - pr.my0;
      pr.fitX += dx; pr.fitY += dy; pr.fitTX += t * dx; pr.fitTY += t * dy;
    }
    bool far = hypotf(m.x - pr.mx0, m.y - pr.my0) >= AIR_CAL_MOVE_PX;
    if (pulse) {  // judged on the fit, not one frame: in bad seeing a single frame can jump a pixel
      const double den = pr.fitN * pr.fitTT - pr.fitT * pr.fitT;
      const double slope = pr.fitN >= 8 && den > 0 ? (pr.fitN * pr.fitTA - pr.fitT * pr.fitA) / den : 0;  // arcsec/s
      far = t >= 6 && fabs(slope) * t >= PC_PULSE_TEST_PX * arcsecPerPx();  // either way: a reversed direction is found too
    }
    if (!running || !m.found || far) endTest();
    return;
  }
  if (!slewDone()) {
    if (millis() - lastPreviewMs >= PREVIEW_EVERY_MS) captureAndAnalyse(false);  // keep the view live
    return;
  }
  const SunResult s = captureAndAnalyse(true);
  switch (pr.step) {
    case PcStep::FIND:
      if (nightExposing()) {  // the Moon or a planet: get the exposure right here before moving on
        if (!s.found && nightExposeMore()) return;
        if (s.found && s.peak >= 250 && (cfg.aec > 1 || cfg.gain > 0) && pr.expTries++ < 60) return;  // autoExposure() is turning it down
        pr.expTries = 0;
        if (s.found) logMsg("Exposure for %s: %d, gain %d (brightest %u).", bodyThe(), cfg.aec, cfg.gain, s.peak);
      }
      if (s.found) {
        logMsg("%s found%s.", skyBodyName(findBody), pr.spiral ? " by the search" : "");  // "Sun found." as before
        pr.step = PcStep::NONE;
        if (calUsable() && (cal.pier < 0 || cal.pier == pierSide())) beginCentring();
        else pcBeginCal(true);
        return;
      }
      pr.spiral++;
      if (!findNext())
        stopFinderf("%s not found within 20 deg. Check the mount is level and faces north, and its site and time.", bodyUc());
      return;
    case PcStep::CAL_N:
      if (!s.found) {
        if (pr.sgnN > 0) {
          logMsg("Lost %s on the test slew: trying south instead", bodyThe());
          pr.sgnN = -1;
          if (!slewTo(pr.ra0, pr.dec0 - CAL_SLEW_DEG)) stopFinder("Calibration slew refused.");
          return;
        }
        stopFinderf("Calibration failed: %s left the view on both test slews.", bodyThe());
        return;
      }
      pr.xN = s.x;
      pr.yN = s.y;
      pr.step = PcStep::CAL_E;
      calSlewE();
      return;
    case PcStep::CAL_E:
      if (!s.found) {
        if (pr.sgnE > 0) {  // (just past the meridian it was west already)
          logMsg("Lost %s on the test slew: trying west instead", bodyThe());
          pr.sgnE = -1;
          calSlewE();
          return;
        }
        stopFinderf("Calibration failed: %s left the view on both test slews.", bodyThe());
        return;
      }
      pcCalVectors(s.x, s.y);
      return;
    case PcStep::CAL_CENTRE:
      if (!s.found) { stopFinderf("Calibration failed: lost %s moving it to the middle.", bodyThe()); return; }
      if (pr.recalAfterCentre) { pr.recalAfterCentre = false; calStart(); return; }
      if (airMode() || (al.holdKnown && al.moveAxis)) testMove(2, s.x, s.y);  // ASIAIR, or MoveAxis already chosen this connection
      else if (al.holdKnown && al.holdPier == cal.pier) { pr.movesDone = true; pcCalDone(); }  // pulses checked on this side
      else pulseCheck(s.x, s.y, 2);
      return;
    case PcStep::CAL_PULSE: {
      if (!s.found) { stopFinderf("Calibration failed: %s left the view checking guide pulses.", bodyThe()); return; }
      const bool north = pr.chkDir == 0;
      float moved = alongPx(s.x - pr.mx0, s.y - pr.my0, north ? cal.nX : cal.eX, north ? cal.nY : cal.eY);  // arcsec
      const float secs = pr.moveMs / 1000.0f;
      const double den = pr.fitN * pr.fitTT - pr.fitT * pr.fitT;
      if (pr.fitN >= 8 && den > 0) moved = (pr.fitN * pr.fitTA - pr.fitT * pr.fitA) / den * secs;
      const float expect = (north ? al.grDec : al.grRa * max(0.05, cos(pr.dec0 * M_PI / 180))) * 3600 * secs;
      logMsg("Guide pulses %s for %.0f s moved %.0f\" (expected about %.0f\")", north ? "north" : "east", secs, moved, expect);
      al.holdKnown = true;
      if (fabsf(moved) >= 0.3f * expect) {
        if (moved < 0) {
          (north ? al.plsSgnN : al.plsSgnE) = -1;
          logMsg("The driver's %s pulses go %s: the finder sends the other one.", north ? "north" : "east", north ? "south" : "west");
        }
        if (!north) { pulseCheck(s.x, s.y, 0); return; }
        al.moveAxis = false;
        al.holdPier = cal.pier;
        saveHold();
        pr.movesDone = true;
        pcCalDone();
        return;
      }
      if (north) { useMoveAxis("Guide pulses north don't move this mount", s.x, s.y); return; }
      if (!al.canMoveAxis) {
        cal.valid = false;  // it can't hold with this calibration
        stopFinderf("Guide pulses don't move this mount, and its driver can't MoveAxis: the finder can't hold the %s.", bodyUc());
        return;
      }
      logMsg("Guide pulses don't move this mount: holding with MoveAxis (timed moves) instead.");
      al.moveAxis = true;
      testMove(2, s.x, s.y);
      return;
    }
    case PcStep::CAL_MOVE_E:
    case PcStep::CAL_MOVE_W:
    case PcStep::CAL_MOVE_N: {
      if (!s.found) { stopFinderf("Calibration failed: %s left the view on a test move.", bodyThe()); return; }
      const bool north = pr.step == PcStep::CAL_MOVE_N, west = pr.step == PcStep::CAL_MOVE_W;
      if (pcAltaz()) {  // MoveAxis on alt-az: azimuth and altitude, each a fixed direction in the picture
        const float secs = pr.moveMs / 1000.0f;
        const double den = pr.fitN * pr.fitTT - pr.fitT * pr.fitT;
        float vx = (s.x - pr.mx0) / secs, vy = (s.y - pr.my0) / secs;
        if (pr.fitN >= 8 && den > 0) {
          vx = (pr.fitN * pr.fitTX - pr.fitT * pr.fitX) / den;
          vy = (pr.fitN * pr.fitTY - pr.fitT * pr.fitY) / den;
        }
        const float sp = hypotf(vx, vy) * arcsecPerPx();
        logMsg("Test move of the %s axis (%s): %.1f\"/s, at %.0f deg in the picture", north ? "altitude" : "azimuth",
               north ? "up" : west ? "one way" : "the other way", sp, atan2f(vy, vx) * 180 / M_PI);
        if (sp < 1.0f) { stopFinder("Calibration failed: the mount hardly moved on MoveAxis."); return; }
        if (!north && !west) { pr.vEx = vx; pr.vEy = vy; testMove(3, s.x, s.y); return; }
        if (west) { pr.vWx = vx; pr.vWy = vy; testMove(0, s.x, s.y); return; }
        // "RA+" and "DEC+" are the azimuth and altitude moves now: centring solves the error along these two.
        cal.raX = pr.vWx; cal.raY = pr.vWy;
        cal.raMinusRate = hypotf(pr.vEx, pr.vEy);
        cal.decX = vx; cal.decY = vy;
        cal.decMinusRate = hypotf(vx, vy);
        const float c = (pr.vWx * vx + pr.vWy * vy) / max(1e-6f, hypotf(pr.vWx, pr.vWy) * hypotf(vx, vy));
        if (fabsf(c) > 0.7f) { cal.valid = false; stopFinder("Calibration failed: the azimuth and altitude moves went the same way."); return; }
        saveHold();
        pr.movesDone = true;
        pcCalDone();
        return;
      }
      float moved = north ? alongPx(s.x - pr.mx0, s.y - pr.my0, cal.nX, cal.nY)
                          : alongPx(s.x - pr.mx0, s.y - pr.my0, cal.eX, cal.eY);
      const float secs = pr.moveMs / 1000.0f;
      // The speed from the fit over every frame: start and stop delays drop out, and jitter averages.
      const double den = pr.fitN * pr.fitTT - pr.fitT * pr.fitT;
      if (pr.fitN >= 8 && den > 0) moved = (pr.fitN * pr.fitTA - pr.fitT * pr.fitA) / den * secs;
      if (west) moved = -moved;  // along the asked direction
      logMsg("Test move %s: %.0f\" in %.1f s (%.1f\"/s)%s", north ? "north" : west ? "west" : "east", fabsf(moved), secs,
             fabsf(moved) / secs, moved < 0 ? ": the other way, swapped" : "");
      if (fabsf(moved) / secs < 1.0f) {
        stopFinder(airMode() ? "Calibration failed: the mount hardly moved on the ASIAIR's move command."
                             : "Calibration failed: the mount hardly moved on MoveAxis.");
        return;
      }
      const double cd = max(0.05, cos(pr.dec0 * M_PI / 180));
      if (airMode()) {
        airSetMoveSpeed(north, moved, pr.moveMs, pr.dec0);
        if (!north) { testMove(0, s.x, s.y); return; }
      } else {
        const double skyAsPerS = fabsf(moved) / secs;
        if (west) {
          al.grRaW = skyAsPerS / 3600.0 / cd;
          testMove(0, s.x, s.y);
          return;
        }
        if (north) { if (moved < 0) axSgnN = -axSgnN; al.grDec = skyAsPerS / 3600.0; }
        else { if (moved < 0) axSgnE = -axSgnE; al.grRa = skyAsPerS / 3600.0 / cd; saveHold(); testMove(3, s.x, s.y); return; }
        saveHold();
      }
      pr.movesDone = true;
      calSetRates();
      pcCalDone();
      return;
    }
    default:
      return;
  }
}

// While holding: after a meridian flip, calibrate again (a few seconds of test slews).
// Returns true if it started a calibration.
bool pcCheckPier() {
  if (!al.canPier || cal.pier < 0 || millis() - pr.lastPierCheck < 10000) return false;
  pr.lastPierCheck = millis();
  const int p = pierSide();
  if (p < 0 || p == cal.pier) return false;
  logMsg("Meridian flip seen (side of pier now %s): calibrating again.", p == 0 ? "east" : "west");
  pcBeginCal(true);
  return true;
}

// While holding: stop if the driver has stopped tracking (a meridian or horizon limit, or someone pressed stop).
// Returns true if it stopped. Not during a MoveAxis move, when drivers may report tracking off.
bool pcCheckTracking() {
  if (airMode() || axAxis >= 0 || millis() - pr.lastTrackCheck < PC_TRACK_CHECK_MS) return false;
  pr.lastTrackCheck = millis();
  bool on = true;
  if (!getBool("tracking", &on) || on) return false;
  stopFinder("Holding lost: the mount stopped tracking (a meridian or horizon limit in its driver?). Check the mount, then press Find again.");
  return true;
}

// The same, without waiting for the 10 s between checks (before a centring slew).
bool pcCheckPierNow() {
  pr.lastPierCheck = millis() - 10000;
  return pcCheckPier();
}

const char* pcError() { return al.err; }
// Short name of the current PC mode step, for the screen.
const char* pcStepName() {
  switch (pr.step) {
    case PcStep::FIND: return pr.spiral ? "search" : "GoTo";
    case PcStep::CAL_N: return pr.sgnN > 0 ? "N" : "S";
    case PcStep::CAL_E: return pr.sgnE > 0 ? "E" : "W";
    case PcStep::CAL_MOVE_E: case PcStep::CAL_MOVE_W: case PcStep::CAL_MOVE_N: return "move";
    case PcStep::CAL_PULSE: return "pulse";
    case PcStep::CAL_CENTRE: return "centre";
    case PcStep::CENTRE: return "slew";
    default: return "";
  }
}

// For /status.
void pcStatusJson(String& out) {
  out += "\"pc\":{\"drive\":";
  out += pc.drive;
  out += ",\"ssid\":";
  jsonStr(out, pc.ssid);
  out += ",\"passSet\":";
  out += pc.pass[0] ? "true" : "false";
  out += ",\"host\":";
  jsonStr(out, pc.host);
  out += ",\"port\":";
  out += pc.port;
  out += ",\"dev\":";
  out += pc.dev;
  out += ",\"sta\":";
  jsonStr(out, pcStaText());
  out += ",\"ip\":";
  jsonStr(out, WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "");
  out += ",\"apOn\":"; out += apIsOn ? "true" : "false";
  out += ",\"apStay\":"; out += apStay ? "true" : "false";
  {  // is this phone on SolarFinder? (its address is in the finder's own network)
    const IPAddress c = server.client().remoteIP(), a = WiFi.softAPIP();
    out += ",\"viaAp\":"; out += apIsOn && c[0] == a[0] && c[1] == a[1] && c[2] == a[2] ? "true" : "false";
  }
  out += ",\"link\":";
  char b[112];
  if (al.open && indiMode()) snprintf(b, sizeof(b), "connected to %.30s on %s", al.name, al.ip.toString().c_str());
  else if (al.open && airMode() && airRelayUsed()) snprintf(b, sizeof(b), "connected to %s:%u via Astro Rig Monitor's relay (%s)", al.ip.toString().c_str(), al.port, airRelayText().c_str());
  else if (al.open) snprintf(b, sizeof(b), "connected to %s:%u (device %d)", al.ip.toString().c_str(), al.port, al.dev);
  else snprintf(b, sizeof(b), "not connected");
  jsonStr(out, b);
  out += ",\"err\":";
  jsonStr(out, al.err);
  out += ",\"relocating\":"; out += airRelocating() ? "true" : "false";
  out += ",\"relocPct\":"; out += airRelocatePct();
  out += ",\"search\":";
  out += mode == Mode::FINDING ? pr.spiral : -1;
  out += ",\"mountType\":"; out += mountTypeSetting();
  out += ",\"altaz\":"; out += pcAltaz() ? "true" : "false";
  out += "}";
}

// /set keys for PC mode. Returns true if any was given.
bool pcHandleSet() {
  bool any = false, wifi = false;
  if (server.hasArg("drive")) { pc.drive = constrain(server.arg("drive").toInt(), 1, 3); any = true; al.open = false; }
  if (server.hasArg("wssid")) { strlcpy(pc.ssid, server.arg("wssid").c_str(), sizeof(pc.ssid)); any = wifi = true; }
  if (server.hasArg("wpass")) { strlcpy(pc.pass, server.arg("wpass").c_str(), sizeof(pc.pass)); any = wifi = true; }
  if (server.hasArg("ahost")) { strlcpy(pc.host, server.arg("ahost").c_str(), sizeof(pc.host)); any = true; al.open = false; }
  if (server.hasArg("aport")) { pc.port = constrain(server.arg("aport").toInt(), 1, 65535); any = true; al.open = false; }
  if (server.hasArg("adev"))  { pc.dev = constrain(server.arg("adev").toInt(), -1, 99); any = true; al.open = false; }
  if (server.hasArg("mounttype")) {  // kept on its own, so the PC settings' saved size doesn't change
    mountType = constrain(server.arg("mounttype").toInt(), 0, 2);
    prefs.begin("solarfinder", false); prefs.putInt("mounttype", mountType); prefs.end();
    al.open = false;
    if (mode != Mode::IDLE && mode != Mode::ERROR) stopFinder("Stopped: mount settings changed.");
  }
  if (any) {
    al.err[0] = 0;  // the last error was for the old settings
    if (mode != Mode::IDLE && mode != Mode::ERROR) stopFinder("Stopped: mount settings changed.");
    pcSave();
  }
  if (wifi) pcWifiBegin();
  return any;
}
