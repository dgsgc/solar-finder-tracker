// WiFi setup over USB (Improv, ImprovPacket.h): the web installer, or tools/wifi_setup.py, gives the finder its WiFi
// through the USB lead, so the phone or computer never has to leave its own network (22 Dec 2026, after the
// SolarFinder WiFi route proved too hard outdoors).
// New details are kept if they work, or if that network isn't in range here (set up indoors for a garden WiFi).
// A wrong password puts the old details back. Passwords are never logged. Only while the finder is stopped.
#include "ImprovPacket.h"

static improv::Parser impIn;
static bool impTrying = false;
static uint32_t impSince = 0;
static char impOldSsid[33], impOldPass[65];
static bool impBle = false;  // the question came over Bluetooth (Ble.ino): so do the answers

#ifdef SFT_SIM
bool improvFeed(uint8_t) { return false; }
void improvUpdate() {}
bool improvHeader() { return false; }
#else
static void impSend(uint8_t type, const uint8_t* d, uint8_t len) {
#if BLE_SETUP
  if (impBle) { bleAnswer(type, d, len); return; }
#endif
  uint8_t out[improv::MAX_PACKET + 1];
  Serial.write(out, improv::build(out, type, d, len));
}
static void impByte(uint8_t type, uint8_t v) { impSend(type, &v, 1); }
static void impResult(uint8_t cmd, const char* const* strs, int count) {
  uint8_t d[255];
  impSend(improv::TYPE_RESULT, d, improv::result(d, cmd, strs, count));
}
static void impJoined(uint8_t cmd) {
  char url[32];
  snprintf(url, sizeof(url), "http://%s", WiFi.localIP().toString().c_str());
  const char* s[] = {url};
  impByte(improv::TYPE_STATE, improv::STATE_PROVISIONED);
  impResult(cmd, s, 1);
}

// A WiFi search, a few seconds (the finder is stopped). The first one after a restart can fail: up to 3 tries.
static int impSearch() {
  if (WiFi.status() != WL_CONNECTED) pcWifiPause();  // it can't start while the finder is trying to join
  if (!(WiFi.getMode() & WIFI_STA)) WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  for (int k = 0; k < 2 && n <= 0; k++) { delay(500); n = WiFi.scanNetworks(); }
  return n;
}

static void impScan() {
  const int n = impSearch();
  for (int i = 0; i < n && i < 30; i++) {
    const String name = WiFi.SSID(i);
    if (!name.length() || name.startsWith(AP_SSID)) continue;
    char rssi[8];
    snprintf(rssi, sizeof(rssi), "%d", (int)WiFi.RSSI(i));
    const char* s[] = {name.c_str(), rssi, WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"};
    impResult(improv::CMD_SCAN, s, 3);
  }
  WiFi.scanDelete();
  impResult(improv::CMD_SCAN, nullptr, 0);  // the end of the list
}

static void impRun(const uint8_t* d, size_t len);
static void impHandle() {
  if (impIn.type() != improv::TYPE_RPC) return;
  if (!impTrying) impBle = false;
  impRun(impIn.data(), impIn.len());
}
// A question from Bluetooth: the same commands (Ble.ino).
void improvFromBle(const uint8_t* d, size_t len) {
  if (!impTrying) impBle = true;
  impRun(d, len);
}
static void impRun(const uint8_t* d, size_t len) {
  if (len < 2 || (size_t)d[1] + 2 > len) { impByte(improv::TYPE_ERROR, improv::ERR_BAD_PACKET); return; }
  const bool stopped = mode == Mode::IDLE || mode == Mode::ERROR;
  switch (d[0]) {
    case improv::CMD_STATE:
      if (impTrying) impByte(improv::TYPE_STATE, improv::STATE_PROVISIONING);
      else if (WiFi.status() == WL_CONNECTED) impJoined(improv::CMD_STATE);
      else impByte(improv::TYPE_STATE, improv::STATE_READY);
      return;
    case improv::CMD_INFO: {
      const char* s[] = {"SFT Solar Finder & Tracker", FW_VERSION, BOARD_NAME, hostName()};
      impResult(improv::CMD_INFO, s, 4);
      return;
    }
    case improv::CMD_SCAN:
      if (!stopped || impTrying) { impByte(improv::TYPE_ERROR, improv::ERR_BUSY); return; }
      impScan();
      return;
    case improv::CMD_WIFI: {
      if (!stopped || impTrying) { impByte(improv::TYPE_ERROR, improv::ERR_BUSY); return; }
      char ssid[33], pass[65];
      if (!improv::wifiArgs(d + 2, d[1], ssid, pass)) { impByte(improv::TYPE_ERROR, improv::ERR_BAD_PACKET); return; }
      strlcpy(impOldSsid, pc.ssid, sizeof(impOldSsid));
      strlcpy(impOldPass, pc.pass, sizeof(impOldPass));
      impByte(improv::TYPE_ERROR, improv::ERR_NONE);
      impByte(improv::TYPE_STATE, improv::STATE_PROVISIONING);
      strlcpy(pc.ssid, ssid, sizeof(pc.ssid));
      strlcpy(pc.pass, pass, sizeof(pc.pass));
      pcWifiBegin();
      impTrying = true;
      impSince = millis();
      return;
    }
    default: impByte(improv::TYPE_ERROR, improv::ERR_UNKNOWN_CMD);
  }
}

// A byte from the USB line. True if it's part of an Improv packet (so not a typed command).
bool improvFeed(uint8_t b) {
  switch (impIn.feed(b, millis())) {
    case improv::Feed::TEXT: return false;
    case improv::Feed::PACKET: impHandle(); memset(impIn.buf, 0, sizeof(impIn.buf)); return true;
    case improv::Feed::BAD: impByte(improv::TYPE_ERROR, improv::ERR_BAD_PACKET); return true;
    default: return true;
  }
}
bool improvHeader() { return impIn.n == 6; }  // "IMPROV" just came: drop it from the typed line

// Each loop: how joining the new network went.
void improvUpdate() {
  if (!impTrying) return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == pc.ssid) {
    impTrying = false;
    pcSave();
    logMsg("Wi-Fi set over %s: joined '%s', saved. Open http://%s.local or http://%s", impBle ? "Bluetooth" : "USB", pc.ssid, hostName(), WiFi.localIP().toString().c_str());
    impJoined(improv::CMD_WIFI);
    return;
  }
  if (millis() - impSince < 18000) return;  // before pcWifiKeep() gives up on this try (20 s)
  impTrying = false;
  const int n = impSearch();
  bool seen = n <= 0;  // a failed search proves nothing: treat it as in range
  // Too weak to join from here, and it never turned the password down: as good as out of range.
  for (int i = 0; i < n; i++) seen |= WiFi.SSID(i) == pc.ssid && (WiFi.RSSI(i) > -80 || staRefused());
  WiFi.scanDelete();
  if (seen) {
    logMsg("Wi-Fi set over %s: couldn't join '%s' (wrong password?). Not saved.", impBle ? "Bluetooth" : "USB", pc.ssid);
    strlcpy(pc.ssid, impOldSsid, sizeof(pc.ssid));
    strlcpy(pc.pass, impOldPass, sizeof(pc.pass));
  } else {
    logMsg("Wi-Fi set over %s: '%s' isn't in range here, or too weak. Saved: the finder joins it where it is.", impBle ? "Bluetooth" : "USB", pc.ssid);
    pcSave();
  }
  pcWifiBegin();
  impByte(improv::TYPE_STATE, improv::STATE_READY);
  impByte(improv::TYPE_ERROR, improv::ERR_NO_CONNECT);
}
#endif
