#pragma once
#include <WiFi.h>
// Alpaca discovery: the pretend server answers each broadcast when it is up.
class WiFiUDP {
  int pending = 0;
 public:
  bool begin(uint16_t) { return true; }
  void beginPacket(const IPAddress&, uint16_t) {}
  void print(const char*) {}
  void endPacket() { if (simAlpacaUp) pending = 1; }
  int parsePacket() { if (pending) { pending = 0; return 20; } return 0; }
  int read(char* b, size_t n) { return snprintf(b, n, "{\"AlpacaPort\":11111}"); }
  IPAddress remoteIP() { return IPAddress(192, 168, 4, 2); }
  void stop() {}
};
