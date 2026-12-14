// The case screen of the full build: a 2.4" ST7789 TFT used landscape (320 x 240), read in the case's shade under a hood.
// Black background, one huge coloured word (the status light's colour) and one big number. Turning the
// knob moves through the screens; the design is tools/tft_mock.html (preview: /tft).
//   0 Status   1 Details   2 Set target   3 Calibrate   4 Settings
// Without a TFT the knob and buttons drive the OLED's menu instead (Panel.ino).

constexpr int TFT_PAGES = 5;
static int tftPage = 0;
static bool tftEdit = false;  // Settings: changing the selected item
static int tftSel = 0;
static bool tftFlip = false;
bool tftOn = false;

// ---------------- Settings on the box ----------------
// Each item shows its value and changes by one step per click. Changes apply at once and are saved
// when editing ends (Confirm, Return or turning back to Status).
constexpr int SET_N = 9;
static const char* const SET_NAMES[SET_N] = {"Auto exposure", "Exposure", "Lens focal", "Close enough",
                                             "Keep guiding", "RA only", "Buzzer", "Frame size", "Upside down"};
static int pendingFrame = -1;  // the frame size is applied when editing ends (restarts the camera)

static void setValue(int i, char* b, size_t n) {
  switch (i) {
    case 0: snprintf(b, n, "%s", cfg.autoExp ? "on" : "off"); break;
    case 1: snprintf(b, n, "%d", cfg.aec); break;
    case 2: snprintf(b, n, "%.1f mm", cfg.focalMm); break;
    case 3: snprintf(b, n, "%.1f px", cfg.deadzonePx); break;
    case 4: snprintf(b, n, "%s", cfg.hold ? "on" : "off"); break;
    case 5: snprintf(b, n, "%s", raOnly ? "on" : "off"); break;
    case 6: snprintf(b, n, "%s", buzzerName()); break;
    case 7: snprintf(b, n, "%s", FRAME_OPTIONS[pendingFrame >= 0 ? pendingFrame : frameIdx].name); break;
    default: snprintf(b, n, "%s", tftFlip ? "yes" : "no"); break;
  }
}

static void setAdjust(int i, int d) {
  switch (i) {
    case 0: cfg.autoExp = !cfg.autoExp; break;
    case 1: cfg.aec = constrain(d > 0 ? (int)(cfg.aec * 1.25f) + 1 : (int)(cfg.aec / 1.25f), 1, 1200);
            cfg.autoExp = false; applyExposure(); break;
    case 2: cfg.focalMm = constrain(roundf((cfg.focalMm + d * (cfg.focalMm < 20 ? 0.1f : 0.5f)) * 10) / 10, 2.0f, 200.0f); break;
    case 3: cfg.deadzonePx = constrain(roundf((cfg.deadzonePx + d * 0.1f) * 10) / 10, 0.1f, 20.0f); break;
    case 4: cfg.hold = !cfg.hold; break;
    case 5: setRaOnly(!raOnly); break;
    case 6: setBuzzerType((buzzerType + (d > 0 ? 1 : 2)) % 3); chirp(); break;
    case 7: {
      const int n = psramFound() ? FRAME_OPTION_N : 1;
      pendingFrame = ((pendingFrame >= 0 ? pendingFrame : frameIdx) + d + n) % n;
      break;
    }
    default: tftSetFlip(!tftFlip); break;
  }
}

static void setEditEnd() {
  if (!tftEdit) return;
  tftEdit = false;
  saveSettings();
  if (pendingFrame >= 0 && pendingFrame != frameIdx) {
    if (mode != Mode::IDLE || tc.active) logMsg("Frame size: stop the finder first.");
    else changeFrameOption(pendingFrame);
  }
  pendingFrame = -1;
}

// ---------------- Knob and buttons (Controls.ino calls these) ----------------
void uiTurn(int d) {
  if (!tftOn) { panelKnob(d); return; }
  if (tftPage == 4 && tftEdit) { setAdjust(tftSel, d); return; }
  if (tftPage == 4) {
    // Turning walks the settings list, then on to the next screen.
    const int s = tftSel + d;
    if (s >= 0 && s < SET_N) { tftSel = s; return; }
  }
  tftPage = (tftPage + d + TFT_PAGES) % TFT_PAGES;
  if (tftPage == 4) tftSel = d > 0 ? 0 : SET_N - 1;
}

void uiConfirm() {
  if (!tftOn) { panelPress(true); return; }
  switch (tftPage) {
    case 2: if (!tc.active && mode == Mode::IDLE) beginTargetCapture(TARGET_COUNTDOWN_MS); break;
    case 3: if (mode == Mode::IDLE) calibrateNow(false); break;
    case 4: if (tftEdit) setEditEnd(); else tftEdit = true; break;
    default: break;
  }
}

void uiReturn() {
  if (!tftOn) { panelPress(false); return; }
  if (tftEdit) { setEditEnd(); return; }
  if (tc.active) { tc.active = false; logMsg("Set target cancelled."); }
  tftPage = 0;
}

void uiPush() {
  if (!tftOn) { panelKnobPush(); return; }
  // With Confirm/Return the knob's push is always START / STOP. Without them it is START / STOP on
  // Status, and "do it" on the other screens.
  if (hasConfirmReturn() || tftPage == 0) { setEditEnd(); startStop(); return; }
  if (tftPage == 1) { tftPage = 0; return; }
  uiConfirm();
}

#if BOARD_S3
#include <Arduino_GFX_Library.h>

static Arduino_DataBus* tftBus = nullptr;
static Arduino_GFX* tftPanel = nullptr;
static Arduino_Canvas* g = nullptr;  // drawn off-screen, then sent whole: no flicker

// Most ST7789 modules are IPS panels that need the colours inverted; set false if they come out negative.
constexpr bool TFT_IPS = true;
static const uint16_t C_BG = 0x0000, C_FG = 0xFFFF, C_DIM = RGB565(140, 140, 140), C_LINE = RGB565(48, 48, 48),
                      C_AMBER = RGB565(255, 176, 0), C_BLUE = RGB565(58, 160, 255), C_GREEN = RGB565(46, 224, 106),
                      C_RED = RGB565(255, 59, 48), C_GREY = RGB565(176, 176, 176), C_ORANGE = RGB565(242, 128, 46),
                      C_SEL = RGB565(29, 42, 58);

void tftSetFlip(bool f) {
  tftFlip = f;
  prefs.begin("solarfinder", false); prefs.putBool("tflip", tftFlip); prefs.end();
  if (g) g->setRotation(tftFlip ? 3 : 1);  // landscape, or landscape turned over
}

void tftBegin() {
  if (!HAS_TFT || PIN_TFT_DC < 0 || panelFound()) return;  // the OLED uses the same pins
  prefs.begin("solarfinder", true); tftFlip = prefs.getBool("tflip", false); prefs.end();
  if (PIN_TFT_BL >= 0) { pinMode(PIN_TFT_BL, OUTPUT); digitalWrite(PIN_TFT_BL, HIGH); }
  tftBus = new Arduino_ESP32SPI(PIN_TFT_DC, PIN_TFT_CS >= 0 ? PIN_TFT_CS : GFX_NOT_DEFINED, PIN_TFT_SCK, PIN_TFT_MOSI, GFX_NOT_DEFINED);
  tftPanel = new Arduino_ST7789(tftBus, PIN_TFT_RST, 0, TFT_IPS, 240, 320);
  g = new Arduino_Canvas(240, 320, tftPanel);
  if (!g->begin(40000000)) { logMsg("TFT: not enough memory for the screen buffer."); return; }
  g->setRotation(tftFlip ? 3 : 1);  // landscape (the panel itself is 240 x 320)
  g->setUTF8Print(false);
  g->fillScreen(C_BG);
  g->flush();
  tftOn = true;
  logMsg("TFT screen on (it can't report back: if it stays dark, check the wiring).");
}

static uint16_t lookColour(const Look& l) {
  if (!l.r && !l.g && !l.b) return C_GREY;  // idle: the light is off, the screen says READY in grey
  return RGB565(l.r, l.g, l.b);
}
static int textW(const char* s) {
  int16_t x1, y1; uint16_t w, h;
  g->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  return w;
}
static void text(int x, int y, const char* s, const uint8_t* font, uint16_t col, int align = 0) {
  g->setFont(font);
  g->setTextColor(col);
  const int w = align ? textW(s) : 0;
  g->setCursor(align == 1 ? x - w / 2 : align == 2 ? x - w : x, y);
  g->print(s);
}
// The biggest font in the list that fits the width.
static void textFit(int x, int y, const char* s, int maxW, uint16_t col) {
  static const uint8_t* const F[] = {u8g2_font_fub35_tr, u8g2_font_fub30_tr, u8g2_font_fub25_tr, u8g2_font_fub20_tr};
  for (const uint8_t* f : F) { g->setFont(f); if (textW(s) <= maxW || f == F[3]) { text(x, y, s, f, col, 1); return; } }
}
// Word-wrapped lines, centred; returns lines drawn.
static int textWrap(int x, int y, int maxW, int lineH, int maxLines, const char* s, const uint8_t* font, uint16_t col, int align) {
  g->setFont(font);
  char line[64] = "";
  int n = 0;
  while (*s && n < maxLines) {
    while (*s == ' ') s++;
    const char* e = s;
    while (*e && *e != ' ') e++;
    char tryL[64];
    snprintf(tryL, sizeof(tryL), "%s%s%.*s", line, line[0] ? " " : "", (int)(e - s), s);
    if (line[0] && textW(tryL) > maxW) {
      text(x, y + n * lineH, line, font, col, align); n++;
      line[0] = 0;
      continue;  // same word again on the next line
    }
    strlcpy(line, tryL, sizeof(line));
    s = e;
  }
  if (line[0] && n < maxLines) { text(x, y + n * lineH, line, font, col, align); n++; }
  return n;
}

// Small live view: the frame shrunk to w x h in grey, with the target cross.
static void liveView(int bx, int by, int w, int h) {
  g->drawRect(bx - 1, by - 1, w + 2, h + 2, C_LINE);
  const camera_fb_t* fb = camOk ? leaseFrame() : nullptr;
  if (fb) {
    const int k = max(1, frameW / w);
    for (int y = 0; y < h && y * k < frameH; y++) {
      const uint8_t* row = fb->buf + (y * k) * frameW;
      for (int x = 0; x < w && x * k < frameW; x++) {
        const uint8_t v = row[x * k];
        if (v > 12) g->writePixel(bx + x, by + y, RGB565(v, v, v));
      }
    }
  }
  releaseFrame();
  if (targetSet()) {
    const int tx = bx + targetX() * w / frameW, ty = by + targetY() * h / frameH;
    g->drawFastHLine(tx - 9, ty, 6, C_GREEN); g->drawFastHLine(tx + 4, ty, 6, C_GREEN);
    g->drawFastVLine(tx, ty - 9, 6, C_GREEN); g->drawFastVLine(tx, ty + 4, 6, C_GREEN);
  }
}

// Landscape, 320 x 240 (decided 2 Dec 2026): bigger status word, shallower hood, and the live view is
// the camera's own 4:3 shape. Layout as in tools/tft_mock.html.
constexpr int TW = 320, TH = 240, ROW0 = 52, ROWH = 23, STRIP = 16, SET_VIS = 6;

static void dots() {
  const int x0 = TW / 2 - (TFT_PAGES - 1) * 6;
  for (int i = 0; i < TFT_PAGES; i++) {
    if (i == tftPage) g->fillCircle(x0 + i * 12, TH - 8, 4, C_FG);
    else g->fillCircle(x0 + i * 12, TH - 8, 2, C_DIM);
  }
}
static void header(const char* t, uint16_t col, const char* right = nullptr) {
  g->fillRect(0, 0, TW, 28, col);
  text(8, 21, t, u8g2_font_helvB14_tr, C_BG);
  if (right) text(TW - 8, 20, right, u8g2_font_helvR10_tr, C_BG, 2);
}
// Row i of a list (0 = first row under the header).
static void row(int i, const char* name, const char* val, bool sel) {
  const int y = ROW0 + i * ROWH;
  if (sel) g->fillRect(0, y - 17, TW, 22, C_SEL);
  text(10, y, name, u8g2_font_helvR12_tr, C_DIM);
  text(TW - 10, y, val, u8g2_font_helvB12_tr, sel ? C_BLUE : C_FG, 2);
}

// The latest log line (without its time stamp) if it is recent: usually the reason for what's shown.
static bool recentLog(char* out, size_t n) {
  if (!logSeq || millis() - lastLogMs > 120000) return false;
  asciiLine(logBuf[(logSeq - 1) % LOG_LINES], out, n);
  return out[0] != 0;
}

static void drawStatus() {
  const Look l = statusLook();
  const uint16_t col = lookColour(l);
  if (!l.flash || flashPhase()) textFit(TW / 2, 46, l.word, TW - 16, col);
  char big[16] = "", unit[40] = "", msg[120] = "";
  if (mode == Mode::CENTRING && lastSun.found) {
    const float am = lastErrPx * arcsecPerPx() / 60;
    snprintf(big, sizeof(big), am < 10 ? "%.1f'" : "%.0f'", am);
    strcpy(unit, "off target");
  } else if (mode == Mode::CALIBRATING && cr.leg >= 0) {
    snprintf(big, sizeof(big), "%d/%d", cr.leg + 1, raOnlyActive() ? 2 : 4);
    snprintf(unit, sizeof(unit), "%s  %.1f of %.0f px", St4::dirName(legDir(cr.leg)), cr.lastProj, cfg.calTargetPx);
  } else if (mode == Mode::WAITING && waitSeen()) {
    snprintf(big, sizeof(big), "%.0f s", max(0.0f, STILL_MS / 1000.0f - waitStillS()));
    strcpy(unit, "still to take over");
  } else if (tc.active) {
    snprintf(big, sizeof(big), "%d", targetCountdownS());
    strcpy(unit, "hands off the mount");
  }
  if (!recentLog(msg, sizeof(msg))) {
    strlcpy(msg, mode == Mode::IDLE ? (targetSet() ? "Push to start" : "Set the target first: turn to Set target")
                                    : stateText(), sizeof(msg));
  }
  if (big[0]) {
    // Number on the left, live view on the right, message underneath.
    g->setFont(u8g2_font_fub42_tr);
    text(94, 126, big, textW(big) <= 176 ? u8g2_font_fub42_tr : u8g2_font_fub30_tr, C_FG, 1);
    text(94, 150, unit, u8g2_font_helvR10_tr, C_DIM, 1);
    liveView(190, 64, 120, 90);
    textWrap(TW / 2, 184, TW - 20, 19, 2, msg, u8g2_font_helvR12_tr, C_FG, 1);
  } else {
    // Bigger live view in the middle, message underneath.
    liveView(TW / 2 - 72, 62, 144, 108);
    textWrap(TW / 2, 194, TW - 20, 19, 2, msg, u8g2_font_helvR12_tr, C_FG, 1);
  }
  dots();
}

static void drawDetails() {
  char b[40];
  header("DETAILS", C_GREY, "firmware " __DATE__);
  if (lastSun.found) snprintf(b, sizeof(b), "%.0f, %.0f   d %.0f px", lastSun.x, lastSun.y, lastSun.diamPx);
  else strlcpy(b, "not seen", sizeof(b));
  row(0, "Sun", b, false);
  snprintf(b, sizeof(b), "%.1f px", lastSun.found ? lastErrPx : 0.0f); row(1, "Off target", b, false);
  snprintf(b, sizeof(b), "%s%d", cfg.autoExp ? "auto " : "", cfg.aec); row(2, "Exposure", b, false);
  snprintf(b, sizeof(b), "%u / %u", lastSun.peak, lastSun.bg); row(3, "Peak / sky", b, false);
  const float k = arcsecPerPx() / SIDEREAL_ARCSEC_PER_S;
  if (calUsable()) snprintf(b, sizeof(b), "%.2fx / %.2fx", sqrtf(cal.raX * cal.raX + cal.raY * cal.raY) * k,
                            sqrtf(cal.decX * cal.decX + cal.decY * cal.decY) * k);
  else strlcpy(b, "not calibrated", sizeof(b));
  row(4, "Guide speed RA / DEC", b, false);
  snprintf(b, sizeof(b), "%s  %d x %d", sensorName, frameW, frameH); row(5, "Camera", b, false);
  snprintf(b, sizeof(b), "%u KB", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024)); row(6, "Free memory", b, false);
  char n[40];
  snprintf(n, sizeof(n), "WiFi %s", AP_SSID);
  snprintf(b, sizeof(b), "%d connected", WiFi.softAPgetStationNum()); row(7, n, b, false);
}

static void drawTarget() {
  header("SET TARGET", C_ORANGE);
  if (tc.active) {
    char b[8];
    const int s = targetCountdownS();
    snprintf(b, sizeof(b), "%d", s);
    if (s > 0) text(TW / 2, 150, b, u8g2_font_fub49_tn, C_ORANGE, 1);
    text(TW / 2, 192, s > 0 ? "Hands off the mount" : "Measuring...", u8g2_font_helvR14_tr, C_FG, 1);
    return;
  }
  // Instructions on the left, the live view on the right.
  textWrap(10, 54, 152, 20, 8, hasConfirmReturn()
           ? "Centre the Sun in the MAIN camera by hand, then press Confirm. 5 s countdown, then 2 s average."
           : "Centre the Sun in the MAIN camera by hand, then push the knob. 5 s countdown, then 2 s average.",
           u8g2_font_helvR12_tr, C_FG, 0);
  liveView(172, 46, 140, 105);
}

static void drawCalibrate() {
  char b[40];
  header("CALIBRATE", C_BLUE);
  const float k = arcsecPerPx() / SIDEREAL_ARCSEC_PER_S;
  row(0, "Saved", calUsable() ? (raOnlyActive() ? "yes (RA only)" : "yes") : "none", false);
  snprintf(b, sizeof(b), "%.2fx sidereal", sqrtf(cal.raX * cal.raX + cal.raY * cal.raY) * k);
  row(1, "RA speed", calUsable() ? b : "-", false);
  snprintf(b, sizeof(b), "%.2fx sidereal", sqrtf(cal.decX * cal.decX + cal.decY * cal.decY) * k);
  row(2, "DEC speed", raOnlyActive() ? "not used" : calUsable() ? b : "-", false);
  snprintf(b, sizeof(b), "%.1f s", decBacklashMs / 1000.0f);
  row(3, "DEC backlash", raOnlyActive() ? "not used" : decBacklashMs ? b : "none", false);
  textWrap(10, 156, TW - 20, 20, 3, hasConfirmReturn()
           ? "Recalibrate after a meridian flip or after moving the finder. Confirm: start (a few minutes)."
           : "Recalibrate after a meridian flip or after moving the finder. Push: start (a few minutes).",
           u8g2_font_helvR12_tr, C_FG, 0);
}

static void drawSettings() {
  char b[24], v[32];
  snprintf(b, sizeof(b), "%d / %d", tftSel + 1, SET_N);
  header("SETTINGS", C_GREY, b);
  // Six rows on screen: the list scrolls to keep the chosen one in view.
  const int top = constrain(tftSel - SET_VIS + 2, 0, SET_N - SET_VIS);
  for (int i = 0; i < SET_VIS; i++) {
    const int k = top + i;
    setValue(k, b, sizeof(b));
    if (tftEdit && k == tftSel) snprintf(v, sizeof(v), "< %s >", b); else strlcpy(v, b, sizeof(v));
    row(i, SET_NAMES[k], v, k == tftSel);
  }
  if (top > 0) g->fillTriangle(TW / 2 - 5, 37, TW / 2 + 5, 37, TW / 2, 32, C_DIM);                  // more above
  if (top + SET_VIS < SET_N) {
    const int y = ROW0 + SET_VIS * ROWH - 12;
    g->fillTriangle(TW / 2 - 5, y, TW / 2 + 5, y, TW / 2, y + 5, C_DIM);                              // more below
  }
  text(TW / 2, TH - STRIP - 10, tftEdit ? "Turn to change, Confirm keeps" : hasConfirmReturn() ? "Turn to pick, Confirm to change"
                                                                                    : "Turn to pick, push to change",
       u8g2_font_helvR10_tr, C_DIM, 1);
}

void tftUpdate() {
  if (!tftOn) return;
  static uint32_t last = 0;
  if (millis() - last < 200) return;  // 5 frames/s: plenty, and the SPI transfer is ~25 ms
  last = millis();
  g->fillScreen(C_BG);
  switch (tftPage) {
    case 0: drawStatus(); break;
    case 1: drawDetails(); break;
    case 2: drawTarget(); break;
    case 3: drawCalibrate(); break;
    default: drawSettings(); break;
  }
  if (tftPage) {
    // A strip in the status colour, so the state shows on every screen.
    const Look l = statusLook();
    const bool on = !l.flash || flashPhase();
    g->fillRect(0, TH - STRIP, TW, STRIP, on ? lookColour(l) : C_BG);
    text(6, TH - 3, l.word, u8g2_font_helvB10_tr, C_BG);
  }
  g->flush();
}
#else
void tftBegin() {}
void tftUpdate() {}
void tftSetFlip(bool f) { tftFlip = f; }
#endif
