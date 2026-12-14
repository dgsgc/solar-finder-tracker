#pragma once
#include <Arduino.h>
class IPAddress {
 public:
  uint8_t b[4] = {0, 0, 0, 0};
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t c, uint8_t d, uint8_t e) { b[0] = a; b[1] = c; b[2] = d; b[3] = e; }
  String toString() const { char s[20]; snprintf(s, sizeof s, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); return String(s); }
  bool fromString(const char* s) { unsigned a, c, d, e; if (sscanf(s, "%u.%u.%u.%u", &a, &c, &d, &e) != 4) return false; b[0] = a; b[1] = c; b[2] = d; b[3] = e; return true; }
  uint8_t operator[](int i) const { return b[i]; }
  operator uint32_t() const { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
};
enum { WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };
enum { WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
extern bool simStaUp;
extern int simApStations;  // phones on SolarFinder
class WiFiClass {
 public:
  void mode(int) {}
  int getMode() { return WIFI_AP_STA; }
  bool softAPdisconnect(bool = false) { return true; }
  bool softAP(const char*, const char*, int = 1) { return true; }
  void setSleep(bool) {}
  IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
  IPAddress softAPBroadcastIP() { return IPAddress(192, 168, 4, 255); }
  IPAddress broadcastIP() { return IPAddress(0, 0, 0, 0); }
  IPAddress localIP() { return IPAddress(0, 0, 0, 0); }
  IPAddress gatewayIP() { return IPAddress(10, 0, 0, 1); }
  int softAPgetStationNum() { return simApStations; }
  int RSSI() { return -50; }
  int channel() { return 6; }
  void disconnect(bool = false, bool = false) {}
  void setAutoReconnect(bool) {}
  void begin(const char*, const char*) {}
  int status() { return simStaUp ? WL_CONNECTED : WL_DISCONNECTED; }
  bool hostByName(const char*, IPAddress&) { return false; }
};
extern WiFiClass WiFi;
// PC mode: requests go to the pretend Alpaca server in sim_main.cpp (simAlpacaHandle), when it is up.
extern bool simAlpacaUp, simAirUp, simStaUp, simIndiUp;
std::string simIndiHandle(const std::string& in);  // INDI mode: what the finder sent; returns what the server sends back
std::string simIndiPoll();                         // INDI mode: updates the server pushes unasked (coordinates, states)
std::string simAirHandle(const std::string& line);  // ASIAIR mode: one JSON request line in, reply line(s) out
std::string simMainHandle(const std::string& line);  // the ASIAIR's image port (4800): binary replies
std::string simShootHandle(const std::string& line); // the ASIAIR's command port (4700): handshake, Preview, Save
std::string simMainGreeting();                       // ...and what it sends on connecting
void simAdvance(uint64_t us);
std::string simAlpacaHandle(const std::string& request);  // the whole HTTP reply
class WiFiClient {
  std::string req, resp;
  size_t pos = 0;
  bool open = false, answered = false, air = false, indi = false, img = false, cmd = false;
 public:
  bool connect(const IPAddress&, uint16_t port, uint32_t = 0) {
    simAdvance(5000);
    req.clear(); resp.clear(); pos = 0; answered = false;
    air = port == 4400;
    indi = port == 7624;
    img = port == 4800;
    cmd = port == 4700;
    open = indi ? simIndiUp : air || img || cmd ? simAirUp : simAlpacaUp;
    if (img && open) resp = simMainGreeting();
    return open;
  }
  void setTimeout(uint32_t) {}
  int printf(const char* f, ...) {
    char b[1024];
    va_list a; va_start(a, f); const int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    req += b;
    if (indi) { resp += simIndiHandle(b); simAdvance(2000); return n; }  // a persistent XML stream
    if (air || img || cmd) {  // a persistent line-per-request link: answer each complete line
      size_t nl;
      while ((nl = req.find('\n')) != std::string::npos) {
        if (pos >= resp.size()) { resp.clear(); pos = 0; }
        resp += img ? simMainHandle(req.substr(0, nl)) : cmd ? simShootHandle(req.substr(0, nl)) : simAirHandle(req.substr(0, nl));
        req.erase(0, nl + 1);
      }
      simAdvance(20000);
    }
    return n;
  }
  int available() {
    if (!open) return 0;
    if (indi) { if (pos >= resp.size()) { resp.clear(); pos = 0; } resp += simIndiPoll(); }
    if (air || indi || img || cmd) return pos < resp.size() ? (int)(resp.size() - pos) : 0;
    if (!answered) { resp = simAlpacaHandle(req); answered = true; simAdvance(15000); }
    return pos < resp.size() ? (int)(resp.size() - pos) : 0;
  }
  bool connected() { return open && (air || indi || img || cmd || !answered || pos < resp.size()); }
  int read() { return pos < resp.size() ? (uint8_t)resp[pos++] : -1; }
  int read(uint8_t* b, size_t n) {  // about 1 MB/s, as over WiFi
    const size_t k = std::min(n, resp.size() - std::min(pos, resp.size()));
    memcpy(b, resp.data() + pos, k); pos += k;
    simAdvance(k);
    return (int)k;
  }
  void stop() { open = false; }
};
