// Pretend ST-4 driver with the real library's interface and rules (one pulse per axis, max length,
// inhibit). It sets the same GPIO levels the real one would; the pretend mount reads those pins.
#pragma once
#include <Arduino.h>
class St4 {
 public:
  enum Dir : uint8_t { RA_PLUS = 0, RA_MINUS = 1, DEC_PLUS = 2, DEC_MINUS = 3 };
  enum Axis : uint8_t { AXIS_RA = 0, AXIS_DEC = 1 };
  enum Result : uint8_t { OK = 0, ERR_NOT_STARTED, ERR_NO_PIN, ERR_ZERO, ERR_TOO_LONG, ERR_INHIBITED, ERR_AXIS_BUSY, ERR_TIMER };
  struct Pins { int raPlus = -1, raMinus = -1, decPlus = -1, decMinus = -1; bool activeLow = false; };
  static constexpr uint32_t DEFAULT_MAX_PULSE_MS = 30000;

  bool begin(const Pins& p, uint32_t maxPulseMs = DEFAULT_MAX_PULSE_MS) {
    pins_[0] = p.raPlus; pins_[1] = p.raMinus; pins_[2] = p.decPlus; pins_[3] = p.decMinus;
    on_ = p.activeLow ? 0 : 1;
    for (int pin : pins_) if (pin >= 0) digitalWrite(pin, on_ ^ 1);
    max_ = maxPulseMs; started_ = true; instance = this; return true;
  }
  Result pulse(Dir d, uint32_t ms) {
    if (!started_) return ERR_NOT_STARTED;
    if (pins_[d] < 0) return ERR_NO_PIN;
    if (!ms) return ERR_ZERO;
    if (ms > max_) return ERR_TOO_LONG;
    if (inhibit_) return ERR_INHIBITED;
    const int ax = axisOf(d);
    if (active_[ax]) return ERR_AXIS_BUSY;
    active_[ax] = true; dir_[ax] = d; endUs_[ax] = simUs + (uint64_t)ms * 1000;
    digitalWrite(pins_[d], on_);
    pulses++;
    return OK;
  }
  void stop(Axis a) {
    const int b = a == AXIS_RA ? 0 : 2;
    if (pins_[b] >= 0) digitalWrite(pins_[b], on_ ^ 1);
    if (pins_[b + 1] >= 0) digitalWrite(pins_[b + 1], on_ ^ 1);
    active_[a] = false;
  }
  void stop() { stop(AXIS_RA); stop(AXIS_DEC); }
  void setInhibit(bool on) { inhibit_ = on; if (on) stop(); }
  bool inhibited() const { return inhibit_; }
  bool isPulsing() const { return active_[0] || active_[1]; }
  bool isPulsing(Axis a) const { return active_[a]; }
  Dir activeDir(Axis a) const { return dir_[a]; }
  uint32_t remainingMs(Axis a) const { return active_[a] && endUs_[a] > simUs ? (uint32_t)((endUs_[a] - simUs + 999) / 1000) : 0; }
  uint32_t maxPulseMs() const { return max_; }
  static Axis axisOf(Dir d) { return (d == RA_PLUS || d == RA_MINUS) ? AXIS_RA : AXIS_DEC; }
  static const char* dirName(Dir d) { static const char* n[] = {"RA+", "RA-", "DEC+", "DEC-"}; return d <= 3 ? n[d] : "?"; }
  static const char* resultName(Result r) {
    static const char* n[] = {"OK", "not started", "no pin for that direction", "zero duration", "longer than max pulse",
                              "inhibited", "axis already pulsing", "timer error"};
    return r <= ERR_TIMER ? n[r] : "?";
  }
  // Sim: ends pulses whose time is up (the real one uses a hardware timer).
  void simTick() { for (int a = 0; a < 2; a++) if (active_[a] && simUs >= endUs_[a]) stop((Axis)a); }
  // Sim: is this direction's pin at its "on" level?
  bool simOn(int d) const { return pins_[d] >= 0 && digitalRead(pins_[d]) == (int)on_; }
  static St4* instance;
  uint32_t pulses = 0;
 private:
  int pins_[4] = {-1, -1, -1, -1};
  bool active_[2] = {false, false};
  Dir dir_[2] = {RA_PLUS, RA_PLUS};
  uint64_t endUs_[2] = {0, 0};
  uint32_t max_ = DEFAULT_MAX_PULSE_MS, on_ = 1;
  bool inhibit_ = false, started_ = false;
};
