// Full build: knob, Confirm / Return buttons, buzzer and the status light.
// Every part is optional: a pin of -1 in Config.h skips it, and an input that isn't fitted is never
// pressed (internal pull-up). The minimal build has none of them and is used from the phone only.
//
//   Push the knob   START / STOP, from any screen
//   Turn the knob   next / previous screen (TFT), or the menu (OLED)
//   Confirm         do what the screen shows      Return   back, or straight to Status
// With no Confirm / Return buttons, the TFT screens use: on Status, push = START / STOP; on any other
// screen, push = do it (Tft.ino).

// ---------------- What the finder is doing, as one word and one colour ----------------
// Shared by the status light and the TFT, so they always agree (colours as in the plan).
Look statusLook() {
  // Red (8 Dec 2026): slow flash = see the phone, setup needed; fast flash = something's wrong.
  if (!camOk || mode == Mode::ERROR) return {"ERROR", 255, 0, 0, true};
  if (!strcmp(exposureState(), "nofilter")) return {"FILTER?", 255, 0, 0, true};
  switch (mode) {
    case Mode::WAITING:     return waitSeen() ? Look{"SUN FOUND", 255, 140, 0, true} : Look{"WAITING", 255, 140, 0, false};
    case Mode::FINDING:     return {"SEARCHING", 0, 90, 255, false};
    case Mode::CALIBRATING: return {"CALIBRATING", 0, 90, 255, false};
    case Mode::CENTRING:    return centredCount >= 2 ? Look{"HOLDING", 0, 255, 40, false} : Look{"CENTRING", 0, 90, 255, false};
    default: break;
  }
  if (tc.active) return {"SET TARGET", 255, 90, 0, true};
  // Idle (8 Dec 2026): one meaning per colour; red flashes, and purple slowly while it waits for its WiFi. White ready, purple waiting to start by
  // itself, blue working (the mount moves), green holding, red: see the phone (slow setup, fast a problem).
  if (!targetSet()) return {"SET UP", 255, 0, 0, true, true};           // slow: first-time setup not done
  if (lastStopWhy[0] && strncmp(lastStopWhy, "Centred", 7) && strncmp(lastStopWhy, "Calibration saved", 17))
    return {"STOPPED", 255, 0, 0, true};                                // fast: stopped with a problem
  // The WiFi it should join: refused is a problem (the password), out of range is only waiting (22 Dec 2026).
  if (staRefused()) return {"WIFI PASS", 255, 0, 0, true};
  if (staWaiting()) return {"NO WIFI", 160, 0, 255, true, true};
  if (autoWaiting()) return {"AUTO", 160, 0, 255, false};  // purple: will start by itself
  return {"READY", 255, 255, 255, false};                               // white: press Find the Sun
}
bool flashPhase() { return (millis() / 150) % 2 == 0; }  // fast, about 3 Hz: something's wrong
static bool slowPhase() { return (millis() / 700) % 2 == 0; }  // slow, under 1 Hz: setup needed

// ---------------- Status light (WS2812) ----------------
static uint32_t lastRgb = 0xFFFFFFFF;
void lightRefresh() { lastRgb = 0xFFFFFFFF; }  // rewrite the light next time (after the factory check drove it)
static void lightUpdate() {
  if (PIN_LIGHT < 0) return;
  static uint32_t last = 0;
  if (millis() - last < 50) return;
  last = millis();
  const Look l = statusLook();
  const bool on = !l.flash || (l.slow ? slowPhase() : flashPhase());
  const uint32_t rgb = on ? ((uint32_t)l.r << 16 | l.g << 8 | l.b) : 0;
  if (rgb == lastRgb) return;
  lastRgb = rgb;
  rgbLedWrite(PIN_LIGHT, (rgb >> 16) * LIGHT_LEVEL / 255, ((rgb >> 8) & 0xFF) * LIGHT_LEVEL / 255, (rgb & 0xFF) * LIGHT_LEVEL / 255);
}

// ---------------- Buzzer ----------------
// 0 off, 1 active (pin on = beep), 2 passive (the firmware makes the tone). Saved apart from Settings.
int buzzerType = 1;
static const uint16_t* buzzSeq = nullptr;  // on/off durations in ms, ending with 0
static int buzzStep = 0;
static uint32_t buzzAt = 0;
static uint16_t buzzHz = 2700;

static void buzzOut(bool on) {
  if (PIN_BUZZER < 0 || buzzerType == 0) return;
  if (buzzerType == 2) { if (on) tone(PIN_BUZZER, buzzHz); else noTone(PIN_BUZZER); }
  else digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
}
static void buzzPlay(const uint16_t* seq, uint16_t hz) {
  if (PIN_BUZZER < 0 || buzzerType == 0) return;
  buzzSeq = seq; buzzStep = 0; buzzAt = millis(); buzzHz = hz;
  buzzOut(true);
}
static void buzzUpdate() {
  if (!buzzSeq) return;
  if (millis() - buzzAt < buzzSeq[buzzStep]) return;
  buzzAt = millis();
  buzzStep++;
  if (!buzzSeq[buzzStep]) { buzzOut(false); buzzSeq = nullptr; return; }
  buzzOut(buzzStep % 2 == 0);
}
static const uint16_t BEEP_FOUND[] = {120, 100, 120, 0};   // two short
static const uint16_t BEEP_FILTER[] = {300, 200, 300, 0};
static const uint16_t BEEP_ERROR[] = {900, 0};             // one long
static const uint16_t BEEP_CHIRP[] = {15, 0};
static const uint16_t BEEP_DONE[] = {60, 60, 200, 0};
void alertSunFound() { buzzPlay(BEEP_FOUND, 2700); }
void alertError() { buzzPlay(BEEP_ERROR, 1500); }
void alertDone() { buzzPlay(BEEP_DONE, 3200); }
void chirp() { if (!buzzSeq) buzzPlay(BEEP_CHIRP, 4000); }
void setBuzzerType(int t) {
  buzzerType = constrain(t, 0, 2);
  prefs.begin("solarfinder", false); prefs.putInt("buzz", buzzerType); prefs.end();
  if (PIN_BUZZER >= 0 && buzzerType == 1) { pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW); }
}
const char* buzzerName() { return buzzerType == 0 ? "off" : buzzerType == 1 ? "active" : "passive"; }

// Sounds that follow the finder's state, so the rest of the firmware needn't call them.
static void alertsUpdate() {
  static bool wasSeen = false, wasHolding = false;
  static Mode wasMode = Mode::IDLE;
  static uint32_t filterAt = 0;
  const bool seen = waitSeen();
  if (seen && !wasSeen) alertSunFound();
  wasSeen = seen;
  const bool holding = mode == Mode::CENTRING && centredCount >= 2;
  if (holding && !wasHolding) alertDone();
  wasHolding = holding;
  if (mode == Mode::ERROR && wasMode != Mode::ERROR) alertError();
  wasMode = mode;
  // Repeats while the frame is still white at the shortest exposure (CHECK THE SOLAR FILTER).
  if (camOk && !strcmp(exposureState(), "nofilter") && millis() - filterAt > 3000) { filterAt = millis(); buzzPlay(BEEP_FILTER, 2000); }
}

// ---------------- Knob (EC11) and buttons ----------------
static volatile int32_t knobCount = 0;  // quarter steps
static volatile uint8_t knobState = 0;
static void IRAM_ATTR knobIsr() {
  // Quadrature table: +1 / -1 per valid transition, 0 for bounces.
  static const int8_t T[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  const uint8_t s = (digitalRead(PIN_KNOB_A) << 1) | digitalRead(PIN_KNOB_B);
  knobCount += T[(knobState << 2) | s];
  knobState = s;
}
// EC11 knobs give 4 transitions per click (some give 2: set to 2 if one click moves two screens).
constexpr int KNOB_STEPS_PER_DETENT = 4;

static Debounce dbPush{PIN_KNOB_PUSH}, dbConfirm{PIN_CONFIRM}, dbReturn{PIN_RETURN};
// True once on each press.
static bool pressed(Debounce& d) {
  if (d.pin < 0) return false;
  const bool down = digitalRead(d.pin) == LOW;
  const uint32_t now = millis();
  if (down != d.last) { d.last = down; d.at = now; }
  if (now - d.at >= 25 && down != d.stable) { d.stable = down; return down; }
  return false;
}
bool hasConfirmReturn() { return PIN_CONFIRM >= 0 && PIN_RETURN >= 0; }

// What a press does depends on the screen: the TFT if fitted, otherwise the OLED's menu.
void uiTurn(int d);
void uiPush();
void uiConfirm();
void uiReturn();

void controlsBegin() {
  prefs.begin("solarfinder", true);
  buzzerType = constrain(prefs.getInt("buzz", 1), 0, 2);
  prefs.end();
  if (PIN_BUZZER >= 0) { pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW); }
  if (PIN_LIGHT >= 0) rgbLedWrite(PIN_LIGHT, 0, 0, 0);
  for (int p : {PIN_KNOB_PUSH, PIN_CONFIRM, PIN_RETURN}) if (p >= 0) pinMode(p, INPUT_PULLUP);
  if (PIN_KNOB_A >= 0 && PIN_KNOB_B >= 0) {
    pinMode(PIN_KNOB_A, INPUT_PULLUP);
    pinMode(PIN_KNOB_B, INPUT_PULLUP);
    knobState = (digitalRead(PIN_KNOB_A) << 1) | digitalRead(PIN_KNOB_B);
    attachInterrupt(digitalPinToInterrupt(PIN_KNOB_A), knobIsr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_KNOB_B), knobIsr, CHANGE);
  }
}

void controlsUpdate() {
  if (PIN_KNOB_A >= 0) {
    static int32_t used = 0;
    const int32_t c = knobCount;
    const int32_t clicks = (c - used) / KNOB_STEPS_PER_DETENT;
    if (clicks) { used += clicks * KNOB_STEPS_PER_DETENT; uiTurn(clicks > 0 ? 1 : -1); }
  }
  if (pressed(dbPush)) { chirp(); uiPush(); }
  if (pressed(dbConfirm)) { chirp(); uiConfirm(); }
  if (pressed(dbReturn)) { chirp(); uiReturn(); }
  alertsUpdate();
  buzzUpdate();
  lightUpdate();
}

// START / STOP, from the knob or any screen.
void startStop() {
  if (tc.active) { tc.active = false; logMsg("Set target cancelled."); return; }
  if (mode == Mode::ERROR) { logMsg("Error: %s", camOk ? "ST-4 driver not running" : camError); return; }
  if (mode == Mode::IDLE) startFinder();
  else stopFinder("Stopped from the case.");
}
