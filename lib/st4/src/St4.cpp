#include "St4.h"
#include <driver/gpio.h>

// Threading model: call pulse()/stop()/setInhibit() from one task (normally loop()).
// Pulse ends are run by the esp_timer task; shared state is guarded by _mux.

St4::~St4() {
  if (!_started) return;
  stop();
  for (auto& a : _axis) {
    if (a.timer) {
      esp_timer_stop(a.timer);
      esp_timer_delete(a.timer);
      a.timer = nullptr;
    }
  }
}

bool St4::begin(const Pins& pins, uint32_t maxPulseMs) {
  if (_started) return true;

  const int p[4] = {pins.raPlus, pins.raMinus, pins.decPlus, pins.decMinus};

  _onLevel = pins.activeLow ? 0 : 1;
  const uint32_t offLevel = _onLevel ^ 1;

  // Outputs to their off level before anything else, so the mount can't see a phantom pulse.
  // The level is latched before the pin becomes an output, so there is no glitch to "on".
  for (int i = 0; i < 4; i++) {
    if (p[i] < 0) { _pins[i] = -1; continue; }
    if (!GPIO_IS_VALID_OUTPUT_GPIO(p[i])) return false;
    _pins[i] = p[i];
    gpio_set_level((gpio_num_t)p[i], offLevel);
    pinMode(p[i], OUTPUT);
    digitalWrite(p[i], offLevel ? HIGH : LOW);
  }

  _maxPulseMs = maxPulseMs ? maxPulseMs : DEFAULT_MAX_PULSE_MS;

  for (int i = 0; i < 2; i++) {
    _ctx[i] = {this, (Axis)i};
    esp_timer_create_args_t args = {};
    args.callback = &St4::onTimer;
    args.arg = &_ctx[i];
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = (i == AXIS_RA) ? "st4_ra" : "st4_dec";
    if (esp_timer_create(&args, &_axis[i].timer) != ESP_OK) return false;
  }

  _started = true;
  return true;
}

St4::Result St4::pulse(Dir dir, uint32_t ms) {
  if (!_started) return ERR_NOT_STARTED;
  if (dir > DEC_MINUS || pinFor(dir) < 0) return ERR_NO_PIN;
  if (ms == 0) return ERR_ZERO;
  if (ms > _maxPulseMs) return ERR_TOO_LONG;

  const Axis ax = axisOf(dir);
  AxisState& a = _axis[ax];

  portENTER_CRITICAL(&_mux);
  if (_inhibit) { portEXIT_CRITICAL(&_mux); return ERR_INHIBITED; }
  if (a.active) { portEXIT_CRITICAL(&_mux); return ERR_AXIS_BUSY; }
  a.active = true;
  a.dir = dir;
  a.endUs = esp_timer_get_time() + (int64_t)ms * 1000;
  gpio_set_level((gpio_num_t)pinFor(dir), _onLevel);  // ISR-safe, no Arduino locking
  portEXIT_CRITICAL(&_mux);

  if (esp_timer_start_once(a.timer, (uint64_t)ms * 1000) != ESP_OK) {
    portENTER_CRITICAL(&_mux);
    endPulse(ax);
    portEXIT_CRITICAL(&_mux);
    return ERR_TIMER;
  }
  return OK;
}

void St4::onTimer(void* arg) {
  TimerCtx* c = static_cast<TimerCtx*>(arg);
  portENTER_CRITICAL(&c->self->_mux);
  c->self->endPulse(c->axis);
  portEXIT_CRITICAL(&c->self->_mux);
}

void St4::endPulse(Axis axis) {
  // Drive both pins of the axis to off regardless of which was active.
  const int a = (axis == AXIS_RA) ? RA_PLUS : DEC_PLUS;
  const uint32_t off = _onLevel ^ 1;
  if (_pins[a] >= 0) gpio_set_level((gpio_num_t)_pins[a], off);
  if (_pins[a + 1] >= 0) gpio_set_level((gpio_num_t)_pins[a + 1], off);
  _axis[axis].active = false;
  _axis[axis].endUs = 0;
}

void St4::stop(Axis axis) {
  if (!_started) return;
  esp_timer_stop(_axis[axis].timer);  // ESP_ERR_INVALID_STATE if not running: fine
  portENTER_CRITICAL(&_mux);
  endPulse(axis);
  portEXIT_CRITICAL(&_mux);
}

void St4::stop() {
  stop(AXIS_RA);
  stop(AXIS_DEC);
}

void St4::setInhibit(bool on) {
  _inhibit = on;
  if (on) stop();
}

bool St4::isPulsing(Axis axis) const { return _axis[axis].active; }
bool St4::isPulsing() const { return _axis[AXIS_RA].active || _axis[AXIS_DEC].active; }
St4::Dir St4::activeDir(Axis axis) const { return _axis[axis].dir; }

uint32_t St4::remainingMs(Axis axis) const {
  portENTER_CRITICAL(&_mux);
  const bool active = _axis[axis].active;
  const int64_t endUs = _axis[axis].endUs;
  portEXIT_CRITICAL(&_mux);
  if (!active) return 0;
  const int64_t left = endUs - esp_timer_get_time();
  return left > 0 ? (uint32_t)((left + 999) / 1000) : 0;
}

const char* St4::dirName(Dir d) {
  switch (d) {
    case RA_PLUS:   return "RA+";
    case RA_MINUS:  return "RA-";
    case DEC_PLUS:  return "DEC+";
    case DEC_MINUS: return "DEC-";
  }
  return "?";
}

const char* St4::resultName(Result r) {
  switch (r) {
    case OK:              return "OK";
    case ERR_NOT_STARTED: return "not started";
    case ERR_NO_PIN:      return "no pin for that direction";
    case ERR_ZERO:        return "zero duration";
    case ERR_TOO_LONG:    return "longer than max pulse";
    case ERR_INHIBITED:   return "inhibited";
    case ERR_AXIS_BUSY:   return "axis already pulsing";
    case ERR_TIMER:       return "timer error";
  }
  return "?";
}
