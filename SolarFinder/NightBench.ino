// Night bench test: longer exposures and a slower sensor clock, for seeing how faint the
// finder's camera goes on Jupiter, Saturn and a mag 2 star. NIGHT TEST BUILD ONLY (NIGHT_TEST=1): the release has
// none of this. Not tried on a board yet (15 Dec 2026): run "night show" first and check the readback.
//
// USB (115200 baud) or WiFi (/night?do=...), the same words:
//   night show            the sensor, its exposure, frame length and clock registers as they are now
//   night exp <lines>     manual exposure of <lines> sensor lines (auto exposure off until restart)
//   night frame <lines>   OV2640: dummy lines added to each frame; OV5640: the frame length (VTS). Exposure can't
//                         be longer than the frame, so raise this with exp
//   night clk <div>       slow the sensor clock: OV2640 CLKRC divider (1-64), OV5640 system clock divider (1-15).
//                         Each line then takes <div> times longer: exp in lines stays the same, the time grows
//   night gain <0-30>     manual gain
//   night reset           restart the finder (puts the camera back as it was)
// /raw.pgm (WiFi) sends the frame as it is, uncompressed (the live view's JPEG loses faint stars).
#if NIGHT_TEST

static int nightReg(int reg, int mask = 0xFF) {
  sensor_t* s = esp_camera_sensor_get();
  return s ? s->get_reg(s, reg, mask) : -1;
}
static int nightSet(int reg, int value, int mask = 0xFF) {
  sensor_t* s = esp_camera_sensor_get();
  return s ? s->set_reg(s, reg, mask, value) : -1;
}
static bool nightIs5640() {
  sensor_t* s = esp_camera_sensor_get();
  return s && s->id.PID == OV5640_PID;
}
// OV2640 registers: the sensor bank is 0x100 in the driver's set_reg/get_reg (bank 1), the DSP bank 0x000.
constexpr int OV2640_CLKRC = 0x111, OV2640_AEC = 0x110, OV2640_REG04 = 0x104, OV2640_REG45 = 0x145, OV2640_ADVFL = 0x12D,
              OV2640_ADVFH = 0x12E, OV2640_COM8 = 0x113;
// OV5640: exposure in 1/16 lines (0x3500-0x3502), manual AEC/AGC (0x3503), frame length VTS (0x380E/F), and the
// system clock divider (0x3035 bits 7:4).
constexpr int OV5640_EXP_HI = 0x3500, OV5640_EXP_MID = 0x3501, OV5640_EXP_LO = 0x3502, OV5640_AEC_MANUAL = 0x3503,
              OV5640_VTS_HI = 0x380E, OV5640_VTS_LO = 0x380F, OV5640_SC_PLL1 = 0x3035;

static long nightExpLines() {
  if (nightIs5640()) {
    const long e = ((long)(nightReg(OV5640_EXP_HI) & 0x0F) << 16) | (nightReg(OV5640_EXP_MID) << 8) | nightReg(OV5640_EXP_LO);
    return e >> 4;
  }
  return ((long)(nightReg(OV2640_REG45) & 0x3F) << 10) | (nightReg(OV2640_AEC) << 2) | (nightReg(OV2640_REG04) & 0x03);
}

// The registers as they are now, one line (also into /status as "night").
String nightShow() {
  char b[200];
  if (!camOk) return "no camera";
  if (nightIs5640())
    snprintf(b, sizeof b, "OV5640 exp %ld lines, vts %d, sysdiv %d (0x3035=0x%02x), aec manual 0x%02x, gain %d, %dx%d",
             nightExpLines(), (nightReg(OV5640_VTS_HI) << 8) | nightReg(OV5640_VTS_LO), nightReg(OV5640_SC_PLL1) >> 4,
             nightReg(OV5640_SC_PLL1), nightReg(OV5640_AEC_MANUAL), cfg.gain, frameW, frameH);
  else
    snprintf(b, sizeof b, "OV2640 exp %ld lines, dummy lines %d, clkrc 0x%02x (divide by %d), com8 0x%02x, gain %d, %dx%d",
             nightExpLines(), (nightReg(OV2640_ADVFH) << 8) | nightReg(OV2640_ADVFL), nightReg(OV2640_CLKRC),
             (nightReg(OV2640_CLKRC) & 0x3F) + 1, nightReg(OV2640_COM8), cfg.gain, frameW, frameH);
  return b;
}

// One command ("show", "exp 4000", ...): the reply text.
String nightCmd(String a) {
  a.trim();
  const int sp = a.indexOf(' ');
  const String what = sp < 0 ? a : a.substring(0, sp);
  const long v = sp < 0 ? -1 : a.substring(sp + 1).toInt();
  if (what == "show" || what == "") return nightShow();
  if (what == "reset") { logMsg("Night bench: restarting to put the camera back."); delay(300); ESP.restart(); return ""; }
  if (mode != Mode::IDLE && mode != Mode::ERROR) return "finder busy: stop it first";
  if (!camOk) return "no camera";
  if (v < 0) return "usage: night show | exp <lines> | frame <lines> | clk <div> | gain <0-30> | reset";
  cfg.autoExp = false;  // not saved: a restart brings auto exposure back if it was on
  camLock();
  const bool b5640 = nightIs5640();
  int err = 0;
  if (what == "exp") {
    const long e = constrain(v, 1L, 65535L);
    if (b5640) {
      err |= nightSet(OV5640_AEC_MANUAL, 0x03, 0x03);
      const long e16 = e << 4;
      err |= nightSet(OV5640_EXP_HI, (e16 >> 16) & 0x0F) | nightSet(OV5640_EXP_MID, (e16 >> 8) & 0xFF) | nightSet(OV5640_EXP_LO, e16 & 0xFF);
    } else {
      err |= nightSet(OV2640_COM8, 0x00, 0x05);  // AEC and AGC off
      err |= nightSet(OV2640_REG45, (e >> 10) & 0x3F, 0x3F) | nightSet(OV2640_AEC, (e >> 2) & 0xFF) | nightSet(OV2640_REG04, e & 0x03, 0x03);
    }
    cfg.aec = (int)min(e, 1200L);
  } else if (what == "frame") {
    const long f = constrain(v, 0L, 65535L);
    if (b5640) err |= nightSet(OV5640_VTS_HI, (f >> 8) & 0xFF) | nightSet(OV5640_VTS_LO, f & 0xFF);
    else err |= nightSet(OV2640_ADVFH, (f >> 8) & 0xFF) | nightSet(OV2640_ADVFL, f & 0xFF);
  } else if (what == "clk") {
    if (b5640) err |= nightSet(OV5640_SC_PLL1, (int)constrain(v, 1L, 15L) << 4, 0xF0);
    else err |= nightSet(OV2640_CLKRC, (int)constrain(v, 1L, 64L) - 1, 0x3F);
  } else if (what == "gain") {
    cfg.gain = (int)constrain(v, 0L, 30L);
    sensor_t* s = esp_camera_sensor_get();
    if (s) err |= s->set_agc_gain(s, cfg.gain);
  } else {
    camUnlock();
    return "unknown: night show | exp | frame | clk | gain | reset";
  }
  camUnlock();
  const String now = nightShow();
  logMsg("Night bench: %s %ld%s. %s", what.c_str(), v, err ? " (a register write failed)" : "", now.c_str());
  return (err ? "write failed: " : "ok: ") + now;
}

void handleNight() {
  server.send(200, "text/plain", nightCmd(server.arg("do")));
}

// The frame as it is, as a PGM (binary greyscale): the night script saves these.
void handleRawPgm() {
  const camera_fb_t* fb = camOk ? leaseFrame() : nullptr;
  if (!fb) { releaseFrame(); server.send(503, "text/plain", "no frame"); return; }
  char head[40];
  const int n = snprintf(head, sizeof head, "P5\n%d %d\n255\n", frameW, frameH);
  server.setContentLength(n + (size_t)frameW * frameH);
  server.send(200, "image/x-portable-graymap", "");
  server.sendContent(head, n);
  for (int y = 0; y < frameH; y += 16) server.sendContent((const char*)fb->buf + (size_t)y * frameW, (size_t)frameW * min(16, frameH - y));
  releaseFrame();
}
#endif
