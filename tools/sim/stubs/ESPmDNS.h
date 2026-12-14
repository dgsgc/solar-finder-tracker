#pragma once
// Simulator stand-in: the finder's name (mDNS) does nothing here.
class MDNSResponder {
 public:
  bool begin(const char*) { return true; }
  void addService(const char*, const char*, int) {}
  int queryService(const char*, const char*) { return 0; }
};
inline MDNSResponder MDNS;
