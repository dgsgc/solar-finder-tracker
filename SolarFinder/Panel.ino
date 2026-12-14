// Case controls: an optional 128x64 I2C OLED and the one button on GPIO12.
//   Main screen: press = start / stop (or cancel Set target), hold = menu.
//   Menu: press = next item, hold = choose. It closes by itself after 20 s.
// The screen goes on the serial pins (GPIO 3 SDA, GPIO 1 SCL). At boot the finder looks for it there;
// if there is none (or the board is on the USB programmer), the USB serial console stays on.
// The web page picks the controller (SH1106 1.3" or SSD1306 0.96") and can turn the picture upside down.
// The screen is always drawn, even with no screen connected (into memory only), so the web page can
// show a mirror of it (/screen) and press the button (/cmd?do=btn&hold=0|1).

#include <Wire.h>
#include <U8g2lib.h>

// Both share U8g2's one 128x64 buffer; only the chosen one is ever started.
static U8G2_SH1106_128X64_NONAME_F_HW_I2C oledSh1106(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C oledSsd1306(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
// No screen: same 128x64 layout drawn into memory, with callbacks that send nothing.
class OledInMemory : public U8G2 {
 public:
  OledInMemory() : U8G2() { u8g2_Setup_ssd1306_128x64_noname_f(&u8g2, U8G2_R0, u8x8_byte_empty, u8x8_dummy_cb); }
};
static OledInMemory oledMirror;
static U8G2* oled = nullptr;
static bool oledFound = false;
static uint8_t oledAddr = 0x3C;
static int oledType = 0;  // 0 = SH1106 (1.3"), 1 = SSD1306 (0.96")
static bool oledFlip = false;

enum class PanelView : uint8_t { MAIN, MENU, INFO };
static PanelView view = PanelView::MAIN;
static int menuSel = 0;
static uint32_t menuAt = 0;
static const char* const MENU_ITEMS[] = {"Set target", "Calibrate", "Info", "Back"};
constexpr int MENU_N = 4;
constexpr uint32_t MENU_TIMEOUT_MS = 20000;

// Demo of views that can't be produced on the bench (web page: /cmd?do=demo&v=filter|error), for 8 s.
static int demoView = 0;  // 0 none, 1 filter warning, 2 error
static uint32_t demoUntil = 0;
void panelDemo(int v) { demoView = v; demoUntil = millis() + 8000; }
static bool demo(int v) { return demoView == v && (int32_t)(demoUntil - millis()) > 0; }

int panelType() { return oledType; }
bool panelFlip() { return oledFlip; }
bool panelFound() { return oledFound; }
// 1024 bytes: 8 rows of 128 bytes, each byte 8 pixels down (bit 0 at the top).
const uint8_t* panelBuffer() { return oled ? oled->getBufferPtr() : nullptr; }

static void oledStart() {
  oled = oledType == 1 ? (U8G2*)&oledSsd1306 : (U8G2*)&oledSh1106;
  oled->setI2CAddress(oledAddr * 2);
  oled->setBusClock(400000);
  oled->begin();
  oled->setFlipMode(oledFlip ? 1 : 0);
  oled->setFontMode(1);
}

void panelConfigure(int type, bool flip) {
  type = constrain(type, 0, 1);
  const bool restart = type != oledType;
  oledType = type;
  oledFlip = flip;
  prefs.begin("solarfinder", false);
  prefs.putInt("disp", oledType);
  prefs.putBool("dflip", oledFlip);
  prefs.end();
  if (!oledFound) return;
  if (restart) { oled->clearDisplay(); oledStart(); }
  else oled->setFlipMode(oledFlip ? 1 : 0);
}

void panelBegin() {
  prefs.begin("solarfinder", true);
  oledType = constrain(prefs.getInt("disp", 0), 0, 1);
  oledFlip = prefs.getBool("dflip", false);
  prefs.end();

  if (PIN_OLED_SDA < 0 || PIN_OLED_SCL < 0) { oled = &oledMirror; oled->begin(); oled->setFontMode(1); return; }
  // ESP32-CAM: the screen shares the USB serial pins. The S3's serial is its own USB port.
  if (!BOARD_S3) { Serial.flush(); Serial.end(); }
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL, 400000);
  Wire.setTimeOut(20);
  for (uint8_t a : {0x3C, 0x3D}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { oledFound = true; oledAddr = a; break; }
  }
  if (!oledFound) {
    Wire.end();
    if (!BOARD_S3) Serial.begin(115200);
    oled = &oledMirror;  // still drawn, for the web page's mirror
    oled->begin();
    oled->setFontMode(1);
    logMsg(BOARD_S3 ? "No OLED screen found." : "No screen on GPIO 3/1: USB serial console on.");
    return;
  }
  if (!BOARD_S3) serialOn = false;
  oledStart();
  logMsg("Screen found (I2C 0x%02X, driving it as %s).%s", oledAddr,
         oledType == 1 ? "SSD1306" : "SH1106", BOARD_S3 ? "" : " USB serial console off.");
}

// ---------------- Button ----------------
static void shortPress() {
  if (view == PanelView::INFO) { view = PanelView::MAIN; return; }
  if (view == PanelView::MENU) { menuSel = (menuSel + 1) % MENU_N; menuAt = millis(); return; }
  if (tc.active) { tc.active = false; logMsg("Set target cancelled."); return; }
  if (mode == Mode::ERROR) { logMsg("Error: %s", camOk ? "ST-4 driver not running" : camError); return; }
  if (mode == Mode::IDLE) startFinder();
  else stopFinder("Stopped by button.");
}

static void longPress() {
  if (view == PanelView::MAIN) { view = PanelView::MENU; menuSel = 0; menuAt = millis(); return; }
  if (view == PanelView::INFO) { view = PanelView::MAIN; return; }
  view = PanelView::MAIN;
  switch (menuSel) {
    case 0: beginTargetCapture(TARGET_COUNTDOWN_MS); break;
    case 1: calibrateNow(true); break;
    case 2: view = PanelView::INFO; break;
    default: break;
  }
}

// The knob (full build with the OLED instead of the TFT): turning opens the menu and moves through it,
// pushing chooses in the menu and is START / STOP otherwise.
void panelKnob(int d) {
  if (view == PanelView::MAIN) { view = PanelView::MENU; menuSel = 0; menuAt = millis(); return; }
  if (view == PanelView::INFO) { view = PanelView::MAIN; return; }
  menuSel = (menuSel + d + MENU_N) % MENU_N;
  menuAt = millis();
}
void panelKnobPush() {
  if (view == PanelView::MAIN) shortPress();
  else longPress();
}

// The web page's copy of the button.
void panelPress(bool hold) {
  if (hold) longPress();
  else shortPress();
}

static void panelButton() {
  static bool last = false, stable = false, holdFired = false;
  static uint32_t changedAt = 0, pressedAt = 0;
  if (view == PanelView::MENU && millis() - menuAt > MENU_TIMEOUT_MS) view = PanelView::MAIN;
  if (PIN_BUTTON < 0) return;
  const bool down = digitalRead(PIN_BUTTON) == LOW;
  const uint32_t now = millis();
  if (down != last) { last = down; changedAt = now; }
  if (now - changedAt >= 30 && down != stable) {
    stable = down;
    if (down) { pressedAt = now; holdFired = false; }
    else if (!holdFired) shortPress();
  }
  if (stable && !holdFired && now - pressedAt >= BUTTON_HOLD_MS) { holdFired = true; longPress(); }
  if (view == PanelView::MENU && now - menuAt > MENU_TIMEOUT_MS) view = PanelView::MAIN;
}

// ---------------- Drawing ----------------
// Plain ASCII copy of a log line without its time stamp ("…" becomes "...", other non-ASCII is dropped).
static void asciiLine(const String& in, char* out, size_t n) {
  const char* s = in.c_str();
  if (strlen(s) > 9 && s[2] == ':' && s[5] == ':') s += 9;
  size_t j = 0;
  for (; *s && j + 4 < n; s++) {
    const uint8_t c = *s;
    if (c < 0x80) out[j++] = c;
    else if (c == 0xE2 && (uint8_t)s[1] == 0x80 && (uint8_t)s[2] == 0xA6) { memcpy(out + j, "...", 3); j += 3; s += 2; }
  }
  out[j] = 0;
}

// Bottom line: the latest log message for a few seconds (scrolling if long), otherwise the hint.
static void drawFooter(const char* hint) {
  oled->setFont(u8g2_font_6x10_tr);
  const uint32_t age = millis() - lastLogMs;
  if (logSeq) {
    char msg[200];
    asciiLine(logBuf[(logSeq - 1) % LOG_LINES], msg, sizeof(msg));
    const int over = max(0, (int)oled->getStrWidth(msg) - 128);
    const uint32_t dur = 1500 + over * 1000 / 60 + 1500;
    if (age < dur) {
      const int off = age < 1500 ? 0 : min(over, (int)((age - 1500) * 60 / 1000));
      oled->drawStr(-off, 63, msg);
      return;
    }
  }
  oled->drawStr(0, 63, hint);
}

// Word-wrapped text in the 6x10 font, from baseline y. Returns the next baseline.
static int drawWrapped(const char* s, int y, int maxLines) {
  oled->setFont(u8g2_font_6x10_tr);
  const int perLine = 21;
  for (int line = 0; line < maxLines && *s; line++) {
    int n = strlen(s);
    if (n > perLine) {
      n = perLine;
      while (n > 0 && s[n] != ' ') n--;
      if (n == 0) n = perLine;
    }
    char b[24];
    memcpy(b, s, n);
    b[n] = 0;
    oled->drawStr(0, y, b);
    s += n;
    while (*s == ' ') s++;
    y += 10;
  }
  return y;
}

// Small picture of the finder's frame: target cross and the sun.
static void drawMap(int x0, int y0, int w, int h) {
  oled->drawFrame(x0, y0, w, h);
  const float kx = (w - 2) / (float)frameW, ky = (h - 2) / (float)frameH;
  const int tx = x0 + 1 + (int)(targetX() * kx), ty = y0 + 1 + (int)(targetY() * ky);
  oled->drawHLine(tx - 3, ty, 7);
  oled->drawVLine(tx, ty - 3, 7);
  if (lastSun.found) oled->drawCircle(x0 + 1 + (int)(lastSun.x * kx), y0 + 1 + (int)(lastSun.y * ky), 3);
}

static const char* panelHint() {
  if (!camOk) return "Camera not working";
  if (mode == Mode::IDLE && pcMode()) return targetSet() ? "Press: find + hold" : "Press: find the Sun";
  if (!lastSun.found) return "No sun in view";
  if (lastSun.partial) return "Sun at frame edge";
  const char* e = exposureState();
  if (!strcmp(e, "dim") || !strcmp(e, "bright")) return "Exposure adjusting";
  if (mode == Mode::IDLE) return targetSet() ? "Press: start" : "Hold: menu";
  return "Press: stop";
}

static void centreStr(const char* s, int y) { oled->drawStr((128 - (int)oled->getStrWidth(s)) / 2, y, s); }

static void drawBig(const char* s, int y) {
  oled->setFont(u8g2_font_logisoso20_tr);
  oled->drawStr(0, y, s);
}

static void drawMain() {
  const uint32_t now = millis();
  // The filter warning beats everything else, flashing.
  if (demo(1) || !strcmp(exposureState(), "nofilter")) {
    if ((now / 500) % 2) { oled->drawBox(0, 0, 128, 64); oled->setDrawColor(0); }
    oled->setFont(u8g2_font_7x13B_tr);
    centreStr("OVEREXPOSED", 12);
    oled->setFont(u8g2_font_logisoso16_tr);
    centreStr("CHECK THE", 36);
    centreStr("SOLAR FILTER", 59);
    oled->setDrawColor(1);
    return;
  }
  oled->setFont(u8g2_font_7x13B_tr);
  if (tc.active) {
    oled->drawStr(0, 11, "SET TARGET");
    const int left = targetCountdownS();
    char b[8];
    oled->setFont(u8g2_font_logisoso20_tr);
    if (left > 0) { snprintf(b, sizeof(b), "%d", left); centreStr(b, 40); }
    else centreStr("...", 40);
    oled->setFont(u8g2_font_6x10_tr);
    centreStr(left > 0 ? "Hands off the rig" : "Measuring, hands off", 52);
    drawFooter("Press: cancel");
    return;
  }
  if (mode == Mode::ERROR || demo(2)) {
    oled->drawStr(0, 11, "ERROR");
    drawWrapped(demo(2) ? "Camera init failed (0x106). Check the ribbon cable."
                        : camOk ? "ST-4 driver failed to start." : camError, 24, 3);
    drawFooter("See the web page");
    return;
  }
  if (mode == Mode::WAITING) {
    if (!waitSeen()) {
      oled->drawStr(0, 11, "WAITING");
      drawWrapped(pcMode() ? "Waiting for the Sun to come back into view"
                           : "GoTo the Sun now. I take over once it's in view.", 24, 3);
    } else {
      if ((now / 400) % 2) { oled->drawBox(0, 0, 128, 30); oled->setDrawColor(0); }
      centreStr("SUN FOUND", 12);
      centreStr(pcMode() ? "Sun moving" : "Stop the GoTo", 27);
      oled->setDrawColor(1);
      oled->setFont(u8g2_font_6x10_tr);
      const float still = min(waitStillS(), STILL_MS / 1000.0f);
      oled->drawStr(0, 42, "Taking over when still");
      oled->drawFrame(0, 45, 128, 6);
      oled->drawBox(1, 46, (int)(126 * still * 1000 / STILL_MS), 4);
    }
    drawFooter("Press: stop");
    return;
  }
  if (mode == Mode::IDLE && !targetSet()) {
    oled->drawStr(0, 11, "SETUP NEEDED");
    drawWrapped(pcMode() ? "Press to find the Sun, centre it in the main camera, then Menu > Set target"
                         : "Centre the Sun in the main camera, then Menu > Set target", 24, 3);
    const char* e = exposureState();
    char b[32];
    snprintf(b, sizeof(b), "Sun %s  Bright %s", lastSun.found && !lastSun.partial ? "OK" : "--",
             !strcmp(e, "ok") || !strcmp(e, "dim") ? "OK" : "--");
    oled->drawStr(0, 54, b);
    drawFooter(panelHint());
    return;
  }

  const char* title = pcMode() ? "READY (PC)" : "READY";
  if (mode == Mode::FINDING) title = "FINDING SUN";
  else if (mode == Mode::CALIBRATING) title = "CALIBRATING";
  else if (mode == Mode::CENTRING) title = centredCount >= 2 ? "HOLDING" : "CENTRING";
  oled->drawStr(0, 11, title);
  drawMap(78, 13, 50, 38);

  char big[12], small[24];
  if (mode == Mode::FINDING) {
    snprintf(big, sizeof(big), "%s", pcSpiralIndex() ? "" : "GoTo");
    if (pcSpiralIndex()) snprintf(big, sizeof(big), "%d", pcSpiralIndex());
    snprintf(small, sizeof(small), pcSpiralIndex() ? "search /%d" : "slewing", pcSpiralTotal() - 1);
  } else if (mode == Mode::CALIBRATING && pcMode()) {
    snprintf(big, sizeof(big), "%s", pcStepName());
    snprintf(small, sizeof(small), "test slew");
  } else if (mode == Mode::CALIBRATING) {
    const int leg = max(0, cr.leg);
    snprintf(big, sizeof(big), "%s", St4::dirName(legDir(leg)));
    snprintf(small, sizeof(small), "%d/4 %.1f/%.0fpx", leg + 1, cr.leg < 0 ? 0.0f : cr.lastProj, cfg.calTargetPx);
  } else if (lastSun.found) {
    const float ex = targetX() - lastSun.x, ey = targetY() - lastSun.y;
    const float arcmin = sqrtf(ex * ex + ey * ey) * arcsecPerPx() / 60;
    snprintf(big, sizeof(big), arcmin < 10 ? "%.1f'" : "%.0f'", arcmin);
    snprintf(small, sizeof(small), "off target");
  } else {
    snprintf(big, sizeof(big), "--");
    snprintf(small, sizeof(small), "no sun");
  }
  drawBig(big, 40);
  oled->setFont(u8g2_font_6x10_tr);
  oled->drawStr(0, 51, small);
  drawFooter(panelHint());
}

static void drawMenu() {
  oled->setFont(u8g2_font_7x13B_tr);
  oled->drawStr(0, 11, "MENU");
  oled->setFont(u8g2_font_6x10_tr);
  for (int i = 0; i < MENU_N; i++) {
    const int y = 23 + i * 10;
    if (i == menuSel) { oled->drawBox(0, y - 8, 128, 10); oled->setDrawColor(0); }
    oled->drawStr(4, y, MENU_ITEMS[i]);
    oled->setDrawColor(1);
  }
  oled->drawStr(0, 63, "Press: next  Hold: OK");
}

static void drawInfo() {
  char b[40];
  oled->setFont(u8g2_font_7x13B_tr);
  oled->drawStr(0, 11, "INFO");
  oled->setFont(u8g2_font_6x10_tr);
  snprintf(b, sizeof(b), "WiFi %s", AP_SSID);
  oled->drawStr(0, 23, b);
  snprintf(b, sizeof(b), "Pass %s", AP_PASSWORD);
  oled->drawStr(0, 33, b);
  oled->drawStr(0, 43, "http://192.168.4.1");
  snprintf(b, sizeof(b), "Tgt %s Cal %s %s", targetSet() ? "OK" : "--", calUsable() ? "OK" : "--", pcMode() ? "PC" : "ST-4");
  oled->drawStr(0, 53, b);
  oled->drawStr(0, 63, FW_BUILD);
}

void panelUpdate() {
  panelButton();
  if (!oled) return;
  static uint32_t lastDraw = 0;
  const uint32_t now = millis();
  if (now - lastDraw < (oledFound ? 125u : 250u)) return;
  lastDraw = now;
  oled->clearBuffer();
  if (view == PanelView::MENU) drawMenu();
  else if (view == PanelView::INFO) drawInfo();
  else drawMain();
  oled->sendBuffer();
}
