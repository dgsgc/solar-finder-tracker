// St4 — shared ST-4 guide-pulse driver .
//
// Hardware: one PC817(C) optocoupler per direction, driven active-HIGH from a GPIO
// through 330 Ω, with a 10 kΩ pull-down on the GPIO.
// GPIO HIGH -> opto on -> ST-4 line pulled to Common -> mount moves in that direction.
// Pins::activeLow = true inverts this for boards that switch on at LOW, such as the common
// 5 V relay modules (input pulled up to the module's VCC; the GPIO sinks to turn a relay on).
//
// Safety rules enforced here, so each project doesn't have to:
//   - All outputs are driven to their idle (off) level in begin(): LOW, or HIGH if activeLow.
//     Call begin() first thing in setup().
//   - Pulses are non-blocking (esp_timer one-shot). pulse() returns immediately.
//   - Only one direction per axis at a time: a pulse on an axis that is already
//     pulsing is refused, so RA+ and RA- (or DEC+ and DEC-) can never be on together.
//     RA and DEC are independent and may pulse at the same time.
//   - Pulses longer than maxPulseMs are refused (not clamped).
//   - While inhibited, pulses are refused. Setting inhibit also stops any active pulse.
//     The guider inhibits while the camera shutter is open.
//
// Calibration (arcsec/s per direction) belongs to each project, not to this driver.

#pragma once
#include <Arduino.h>
#include <esp_timer.h>

class St4 {
public:
  enum Dir : uint8_t { RA_PLUS = 0, RA_MINUS = 1, DEC_PLUS = 2, DEC_MINUS = 3 };
  enum Axis : uint8_t { AXIS_RA = 0, AXIS_DEC = 1 };

  enum Result : uint8_t {
    OK = 0,
    ERR_NOT_STARTED,   // begin() not called / failed
    ERR_NO_PIN,        // that direction has no pin configured (-1)
    ERR_ZERO,          // duration 0
    ERR_TOO_LONG,      // duration > maxPulseMs
    ERR_INHIBITED,     // inhibit is set
    ERR_AXIS_BUSY,     // a pulse is already running on that axis
    ERR_TIMER,         // esp_timer failure
  };

  struct Pins {
    int raPlus = -1;
    int raMinus = -1;
    int decPlus = -1;
    int decMinus = -1;
    bool activeLow = false;  // true: LOW = pulse on (relay modules with low-level trigger)
  };

  // Default cap: 30 s. A 5 px dither at 135 mm is ~4.4 s, so this is generous.
  static constexpr uint32_t DEFAULT_MAX_PULSE_MS = 30000;

  St4() = default;
  ~St4();
  St4(const St4&) = delete;
  St4& operator=(const St4&) = delete;

  // Drives every configured pin to its off level and creates the timers. Returns false on failure.
  bool begin(const Pins& pins, uint32_t maxPulseMs = DEFAULT_MAX_PULSE_MS);

  // Start a pulse of `ms` milliseconds in direction `dir`. Non-blocking.
  Result pulse(Dir dir, uint32_t ms);

  // Immediately end any pulse on every axis (outputs to their off level).
  void stop();
  // Immediately end any pulse on one axis.
  void stop(Axis axis);

  // While inhibited, pulse() is refused. Turning inhibit on also calls stop().
  void setInhibit(bool on);
  bool inhibited() const { return _inhibit; }

  bool isPulsing() const;            // any axis
  bool isPulsing(Axis axis) const;
  // Direction currently pulsing on an axis; only meaningful if isPulsing(axis).
  Dir activeDir(Axis axis) const;
  // Milliseconds left on the current pulse for an axis (0 if idle).
  uint32_t remainingMs(Axis axis) const;

  uint32_t maxPulseMs() const { return _maxPulseMs; }

  static Axis axisOf(Dir d) { return (d == RA_PLUS || d == RA_MINUS) ? AXIS_RA : AXIS_DEC; }
  static const char* dirName(Dir d);
  static const char* resultName(Result r);

private:
  struct AxisState {
    esp_timer_handle_t timer = nullptr;
    volatile bool active = false;
    volatile Dir dir = RA_PLUS;
    volatile int64_t endUs = 0;
  };

  static void onTimer(void* arg);
  void endPulse(Axis axis);          // must be called with _mux held
  int pinFor(Dir d) const { return _pins[d]; }

  int _pins[4] = {-1, -1, -1, -1};
  AxisState _axis[2];
  uint32_t _maxPulseMs = DEFAULT_MAX_PULSE_MS;
  volatile bool _inhibit = false;
  bool _started = false;
  uint32_t _onLevel = 1;             // GPIO level for "pulse on" (0 if activeLow)
  mutable portMUX_TYPE _mux = portMUX_INITIALIZER_UNLOCKED;

  struct TimerCtx { St4* self; Axis axis; };
  TimerCtx _ctx[2];
};
