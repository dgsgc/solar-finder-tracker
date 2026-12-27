// Stand-in for the Arduino core, so the finder's own code runs on the Mac against a pretend mount.
// Time is simulated: millis() is the pretend clock, and delay() moves it on (and the mount with it).
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cmath>
#include <cctype>
#include <string>
#include <map>
#include <vector>
#include <algorithm>

// ---- The pretend world (sim_main.cpp) ----
extern uint64_t simUs;            // pretend clock, microseconds since boot
void simAdvance(uint64_t us);     // move the clock on, letting the mount move
extern int simPinLevel[64];       // output levels written by the sketch

inline unsigned long millis() { return (unsigned long)(simUs / 1000); }
inline unsigned long micros() { return (unsigned long)simUs; }
inline void delay(uint32_t ms) { simAdvance((uint64_t)ms * 1000); }
inline void yield() {}
inline int64_t esp_timer_get_time() { return (int64_t)simUs; }

#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT 0
#define INPUT_PULLUP 2
#define CHANGE 3
#define IRAM_ATTR
#define PROGMEM
#define F(x) (x)
#define M_PI 3.14159265358979323846
inline void pinMode(int, int) {}
inline void digitalWrite(int p, int v) { if (p >= 0 && p < 64) simPinLevel[p] = v; }
inline int digitalRead(int p) { return (p >= 0 && p < 64) ? simPinLevel[p] : 1; }
inline int digitalPinToInterrupt(int p) { return p; }
inline void attachInterrupt(int, void (*)(), int) {}
inline void tone(int, unsigned) {}
inline void noTone(int) {}
inline void rgbLedWrite(int, int, int, int) {}
inline bool psramFound() { return false; }
inline void* ps_malloc(size_t n) { return malloc(n); }
#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_INTERNAL 2
inline size_t heap_caps_get_largest_free_block(int) { return 100000; }

#include <type_traits>
// By value (a reference to a parameter would dangle).
template <class A, class B> inline typename std::common_type<A, B>::type min(A a, B b) { return a < b ? a : b; }
template <class A, class B> inline typename std::common_type<A, B>::type max(A a, B b) { return a > b ? a : b; }
template <class T, class L, class H> inline T constrain(T x, L lo, H hi) { return x < (T)lo ? (T)lo : x > (T)hi ? (T)hi : x; }

// ---- String ----
class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& c) : s(c) {}
  String(char c) : s(1, c) {}
  String(int v) : s(std::to_string(v)) {}
  String(unsigned v) : s(std::to_string(v)) {}
  String(long v) : s(std::to_string(v)) {}
  String(unsigned long v) : s(std::to_string(v)) {}
  String(float v, int dp = 2) { char b[32]; snprintf(b, sizeof b, "%.*f", dp, v); s = b; }
  String(double v, int dp = 2) { char b[32]; snprintf(b, sizeof b, "%.*f", dp, v); s = b; }
  const char* c_str() const { return s.c_str(); }
  size_t length() const { return s.size(); }
  void reserve(size_t n) { s.reserve(n); }
  long toInt() const { return atol(s.c_str()); }
  float toFloat() const { return (float)atof(s.c_str()); }
  double toDouble() const { return atof(s.c_str()); }
  bool isEmpty() const { return s.empty(); }
  int indexOf(char c, int from) const { auto i = s.find(c, from); return i == std::string::npos ? -1 : (int)i; }
  int indexOf(const char* c, int from = 0) const { auto i = s.find(c, from); return i == std::string::npos ? -1 : (int)i; }
  bool operator==(const char* o) const { return s == o; }
  bool operator!=(const char* o) const { return s != o; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char o) { s += o; return *this; }
  String& operator+=(int o) { s += std::to_string(o); return *this; }
  String& operator+=(unsigned o) { s += std::to_string(o); return *this; }
  String& operator+=(long o) { s += std::to_string(o); return *this; }
  String& operator+=(unsigned long o) { s += std::to_string(o); return *this; }
  String& operator+=(float o) { s += String(o).s; return *this; }
  String& operator+=(double o) { s += String(o).s; return *this; }
  char operator[](size_t i) const { return s[i]; }
  bool startsWith(const char* p) const { return s.rfind(p, 0) == 0; }
  bool endsWith(const char* p) const { const size_t n = strlen(p); return s.size() >= n && s.compare(s.size() - n, n, p) == 0; }
  int indexOf(char c) const { auto i = s.find(c); return i == std::string::npos ? -1 : (int)i; }
  String substring(int a, int b = -1) const { return String(s.substr(a, b < 0 ? std::string::npos : b - a)); }
  void replace(const String& a, const String& b) { for (size_t i = 0; (i = s.find(a.s, i)) != std::string::npos; i += b.s.size()) s.replace(i, a.s.size(), b.s); }
  void trim() { while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back(); while (!s.empty() && isspace((unsigned char)s[0])) s.erase(0, 1); }
};
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }
inline String operator+(const String& a, const char* b) { return String(a.s + b); }
inline String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }

// ---- Serial: the sketch's console goes to the sim's log ----
extern bool simEcho;
class SimSerial {
 public:
  void begin(unsigned long) {}
  void end() {}
  void flush() {}
  int available() { return 0; }
  int read() { return -1; }
  void println(const char* s) { if (simEcho) printf("%s\n", s); }
  void println(const String& s) { println(s.c_str()); }
  void println() { if (simEcho) printf("\n"); }
  void print(const char* s) { if (simEcho) printf("%s", s); }
  int printf(const char* f, ...) { if (!simEcho) return 0; va_list a; va_start(a, f); int n = vprintf(f, a); va_end(a); return n; }
  explicit operator bool() const { return true; }
};
extern SimSerial Serial;

class EspClass {
 public:
  uint32_t getFreeHeap() { return 150000; }
  uint64_t getEfuseMac() { return 0; }
  void restart() { printf("ESP.restart() called\n"); exit(3); }
};
extern EspClass ESP;

// ---- FreeRTOS (only used with PSRAM, which the sim doesn't have) ----
typedef void* SemaphoreHandle_t;
typedef void* TaskHandle_t;
#define portMAX_DELAY 0xffffffff
#define pdMS_TO_TICKS(x) (x)
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return (void*)1; }
inline int xSemaphoreTake(SemaphoreHandle_t, uint32_t) { return 1; }
inline int xSemaphoreGive(SemaphoreHandle_t) { return 1; }
inline int xTaskCreatePinnedToCore(void (*)(void*), const char*, int, void*, int, TaskHandle_t*, int) { return 1; }
inline void vTaskDelay(uint32_t ms) { delay(ms); }
inline void vTaskDelete(void*) {}
