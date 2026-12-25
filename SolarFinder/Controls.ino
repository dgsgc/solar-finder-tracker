// The status light: what the finder is doing, as one word and one colour.

// ---------------- What the finder is doing, as one word and one colour ----------------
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
  // The WiFi it should join: refused is a problem (the password), out of range is only waiting (22 Dec 2026). Both show before
  // first-time setup is done too (25 Dec 2026): without the WiFi there may be no page to do it on.
  if (staRefused()) return {"WIFI PASS", 255, 0, 0, true};
  if (!targetSet() && staWaiting()) return {"NO WIFI", 160, 0, 255, true, true};
  if (!targetSet()) return {"SET UP", 255, 0, 0, true, true};           // slow: first-time setup not done
  if (lastStopWhy[0] && strncmp(lastStopWhy, "Centred", 7) && strncmp(lastStopWhy, "Calibration saved", 17))
    return {"STOPPED", 255, 0, 0, true};                                // fast: stopped with a problem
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

void controlsBegin() { rgbLedWrite(PIN_LIGHT, 0, 0, 0); }
void controlsUpdate() { lightUpdate(); }
