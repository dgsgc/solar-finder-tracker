#pragma once
#include <Arduino.h>
// In memory, fresh for each run.
extern std::map<std::string, std::vector<uint8_t>> simPrefs;
class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  void end() {}
  size_t putBytes(const char* k, const void* d, size_t n) { auto p = (const uint8_t*)d; simPrefs[k] = std::vector<uint8_t>(p, p + n); return n; }
  size_t getBytes(const char* k, void* d, size_t n) { auto it = simPrefs.find(k); if (it == simPrefs.end() || it->second.size() != n) return 0; memcpy(d, it->second.data(), n); return n; }
  template <class T> void put(const char* k, T v) { putBytes(k, &v, sizeof v); }
  template <class T> T get(const char* k, T def) { T v; return getBytes(k, &v, sizeof v) ? v : def; }
  void putInt(const char* k, int v) { put(k, v); }
  int getInt(const char* k, int d) { return get(k, d); }
  void putUInt(const char* k, uint32_t v) { put(k, v); }
  uint32_t getUInt(const char* k, uint32_t d) { return get(k, d); }
  void putBool(const char* k, bool v) { put(k, v); }
  bool getBool(const char* k, bool d) { return get(k, d); }
  void putFloat(const char* k, float v) { put(k, v); }
  float getFloat(const char* k, float d) { return get(k, d); }
  size_t putString(const char* k, const char* v) { return putBytes(k, v, strlen(v) + 1); }
  bool remove(const char* k) { return simPrefs.erase(k) > 0; }
  size_t getString(const char* k, char* d, size_t n) {
    auto it = simPrefs.find(k); if (it == simPrefs.end() || !n) return 0;
    size_t m = std::min(n - 1, it->second.size()); memcpy(d, it->second.data(), m); d[m] = 0; return m; }
};
