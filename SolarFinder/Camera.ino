// Camera: start-up, exposure, frame size, and capture plus Sun detection.
//
// With PSRAM (always, on the S3) the camera runs in its own task on the other
// core: it grabs, finds the Sun and sets the exposure continuously, and publishes the newest result.
// The main loop (web server, guiding) then never waits for the camera, except when it asks for a
// frame exposed after a move ("fresh"). Without PSRAM there is one frame buffer in internal RAM and
// the main loop captures for itself, as before.

// ---------------- Frame size (a setting, saved apart from Settings so changing it keeps the rest) ----
int frameOptionDefault() { return psramFound() ? FRAME_DEFAULT_PSRAM : 0; }
void setFrameOption(int i) {
  i = constrain(i, 0, FRAME_OPTION_N - 1);
  if (!psramFound()) i = 0;  // only 320x240 fits in internal RAM
  frameIdx = i;
  frameW = FRAME_OPTIONS[i].w;
  frameH = FRAME_OPTIONS[i].h;
}
void loadFrameOption() {
  prefs.begin("solarfinder", true);
  const int i = prefs.getInt("frame", -1);
  prefs.end();
  setFrameOption(i < 0 ? frameOptionDefault() : i);
}

// ---------------- Exposure ----------------
static SemaphoreHandle_t camMux = nullptr;  // sensor access and the published frame (task mode)
static void camLock() { if (camMux) xSemaphoreTake(camMux, portMAX_DELAY); }
static void camUnlock() { if (camMux) xSemaphoreGive(camMux); }

void applyExposure() {
  camLock();
  sensor_t* s = esp_camera_sensor_get();
  if (s) {
    s->set_exposure_ctrl(s, 0);  // manual exposure
    s->set_aec2(s, 0);
    s->set_gain_ctrl(s, 0);      // manual gain
    s->set_agc_gain(s, cfg.gain);
    s->set_aec_value(s, cfg.aec);
  }
  camUnlock();
}

// Called with camMux held in task mode.
// The Moon and planets have their own exposure, always automatic: the Sun's (through the film) is far too short for
// them. The Sun's exposure and gain are kept here for the run and put back when it stops.
bool nightExposing() { return nightExpOn; }
void nightExposureBegin() {
  if (!nightExpOn) { dayAec = cfg.aec; dayGain = cfg.gain; }
  nightExpOn = true;
  // The Moon: from the Sun's own exposure, as the film makes the Sun about as bright as the Moon is without it.
  // A planet: from a long one, as it's a point of light.
  if (isPlanet(findBody)) { cfg.aec = 600; cfg.gain = 0; }
  applyExposure();
}
void nightExposureEnd() {
  if (!nightExpOn) return;
  nightExpOn = false;
  cfg.aec = dayAec; cfg.gain = dayGain;
  applyExposure();
}
// A planet's run ends once it's centred, but the page goes on showing it: its exposure stays a while (27 Dec 2026: a black
// picture under "Jupiter is centred").
static uint32_t nightViewAt = 0;
bool nightView() { return nightViewAt != 0; }
void nightViewKeep() { nightViewAt = max(1UL, (unsigned long)millis()); }
void nightViewEnd() { if (!nightViewAt) return; nightViewAt = 0; nightExposureEnd(); }
void nightViewUpdate() { if (nightViewAt && millis() - nightViewAt > 1200000UL) nightViewEnd(); }
// Nothing found: look longer (then with more gain). False when there is no more to give.
bool nightExposeMore() {
  if (cfg.aec >= NIGHT_MAX_AEC && cfg.gain >= NIGHT_MAX_GAIN) return false;
  if (cfg.aec < NIGHT_MAX_AEC) cfg.aec = min(NIGHT_MAX_AEC, cfg.aec * 2 + 1);
  else cfg.gain = min(NIGHT_MAX_GAIN, cfg.gain + 6);
  applyExposure();
  return true;
}

static void autoExposure(const SunResult& r) {
  if (nightExpOn) {
    // Too bright: gain down first, then the exposure. Dim but found: up a little. Not found: nightExposeMore() decides.
    const int aec0 = cfg.aec, gain0 = cfg.gain;
    if (r.found && r.peak >= 250) { if (cfg.gain > 0) cfg.gain = max(0, cfg.gain - 3); else cfg.aec = max(1, (int)(cfg.aec * 0.8f)); }
    else if (r.found && r.peak < 120 && cfg.aec < NIGHT_MAX_AEC) cfg.aec = min(NIGHT_MAX_AEC, (int)(cfg.aec * 1.25f) + 1);
    sensor_t* s = cfg.aec != aec0 || cfg.gain != gain0 ? esp_camera_sensor_get() : nullptr;
    if (s) { s->set_agc_gain(s, cfg.gain); s->set_aec_value(s, cfg.aec); }
    return;
  }
  if (!cfg.autoExp) return;
  // Turn down whenever the brightest area is saturated, even if no disk was found (a frame that
  // is white all over is never "found"). Only turn up when a disk is found but dim.
  int aec = cfg.aec;
  if (r.peak >= 250) aec = (int)(aec * (r.bg >= 200 ? 0.5f : 0.8f));
  else if (r.found && r.peak < 170) aec = (int)(aec * 1.25f) + 1;
  aec = constrain(aec, 1, 1200);
  if (aec != cfg.aec) {
    cfg.aec = aec;
    sensor_t* s = esp_camera_sensor_get();
    if (s) s->set_aec_value(s, aec);
  }
}

// Focus aid: 99.5th percentile of a 4-pixel-span gradient. A sharp edge gives a high value,
// a blurred glow a low one. Only meaningful compared with itself while turning the lens.
// Sampled on a grid so a big frame costs about the same as a small one.
int computeSharpness(const uint8_t* img, int w, int h) {
  static uint32_t hist[511];
  memset(hist, 0, sizeof(hist));
  const int step = max(2, w / 160);
  uint32_t n = 0;
  for (int y = 2; y < h - 2; y += step) {
    const uint8_t* r = img + y * w;
    for (int x = 2; x < w - 2; x += step) {
      const int g = abs(r[x + 2] - r[x - 2]) + abs(r[x + 2 * w] - r[x - 2 * w]);
      hist[g]++;
      n++;
    }
  }
  uint32_t acc = 0, lim = n - n / 200;
  for (int g = 0; g < 511; g++) { acc += hist[g]; if (acc >= lim) return g; }
  return 510;
}

// ---------------- Start / stop ----------------
static TaskHandle_t camTaskH = nullptr;
static volatile bool camTaskRun = false;
static bool camTaskMode = false;     // true while the camera task owns capturing
static camera_fb_t* pubFb = nullptr; // task mode: newest analysed frame
static camera_fb_t* leasedFb = nullptr;
static int64_t pubStartUs = 0;       // when that frame's exposure started (since boot)
static SunResult pubSun;
static int pubSharp = 0;
static uint32_t pubSeq = 0;

static void camTask(void*);

bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = CAM_Y2; c.pin_d1 = CAM_Y3; c.pin_d2 = CAM_Y4; c.pin_d3 = CAM_Y5;
  c.pin_d4 = CAM_Y6; c.pin_d5 = CAM_Y7; c.pin_d6 = CAM_Y8; c.pin_d7 = CAM_Y9;
  c.pin_xclk = CAM_XCLK; c.pin_pclk = CAM_PCLK; c.pin_vsync = CAM_VSYNC; c.pin_href = CAM_HREF;
  c.pin_sccb_sda = CAM_SIOD; c.pin_sccb_scl = CAM_SIOC;
  c.pin_pwdn = -1; c.pin_reset = -1;  // not on this board: only cutting the power resets the camera
  c.xclk_freq_hz = 20000000;  // 10 MHz gave 3 frames/s at 640x480 (7 Dec 2026)
  c.pixel_format = PIXFORMAT_GRAYSCALE;
  c.frame_size = FRAME_OPTIONS[frameIdx].size;
  c.jpeg_quality = 12;
  c.grab_mode = CAMERA_GRAB_LATEST;
  // With PSRAM: three buffers, so the task can capture into one while the newest is published and
  // another is still being sent to the page.
  if (psramFound()) { c.fb_location = CAMERA_FB_IN_PSRAM; c.fb_count = 3; }
  else              { c.fb_location = CAMERA_FB_IN_DRAM;  c.fb_count = 1; }

  esp_err_t err = ESP_FAIL;
  for (int attempt = 0; attempt < 2 && err != ESP_OK; attempt++) {
    err = esp_camera_init(&c);
    if (err != ESP_OK && !attempt) { logMsg("Camera init failed (0x%x), retrying", err); esp_camera_deinit(); }
  }
#ifndef SFT_SIM
  // The camera's clock pin, driven as gently as it goes. At the usual strength its 20 MHz clock drowned the board's own WiFi
  // (25 Dec 2026: replies lost and pages of 1 to 8 s; 0.1 s like this, every time it was switched back and forth). It stays
  // running through a software restart, so only a full reset or this quietens it. Set after every start (that puts it back), and
  // after a failed one too: the clock runs on.
  gpio_set_drive_capability((gpio_num_t)CAM_XCLK, GPIO_DRIVE_CAP_0);
#endif
  if (err != ESP_OK) {
    // 0x105 nothing answered; 0x106 something answered that isn't a camera (no camera: the lines float).
    if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_NOT_SUPPORTED)
      snprintf(camError, sizeof(camError), "No camera found (0x%x): check it's fitted and its ribbon is fully in, latch closed.", err);
    else snprintf(camError, sizeof(camError), "Camera init failed (0x%x). Check the ribbon cable.", err);
    logMsg("%s", camError);
    return false;
  }
  sensor_t* s = esp_camera_sensor_get();
  if (s && s->id.PID == OV5640_PID) { sensorName = "OV5640"; sensorWidthMm = SENSOR_WIDTH_OV5640_MM; }
  else if (s && s->id.PID == OV2640_PID) { sensorName = "OV2640"; sensorWidthMm = SENSOR_WIDTH_MM; }
  else {
    sensorName = "unknown";
    logMsg("Warning: sensor PID 0x%x is not an OV2640 or OV5640. Exposure range and optics may differ.", s ? s->id.PID : 0);
  }
  applyExposure();
  camError[0] = 0;

  camTaskMode = psramFound();
  if (camTaskMode) {
    if (!camMux) camMux = xSemaphoreCreateMutex();
    camTaskRun = true;
    // Core 0 on a dual-core chip (the Arduino loop and web server run on core 1).
    xTaskCreatePinnedToCore(camTask, "cam", 8192, nullptr, 2, &camTaskH, 0);
  }
  logMsg("Camera ready: %s, %dx%d grayscale, %s", sensorName, frameW, frameH,
         camTaskMode ? "PSRAM, camera on core 0" : "no PSRAM, one buffer");
  return true;
}

// Stops capturing and frees the camera (before a re-init, a frame size change or a restart).
void stopCamera() {
  if (camTaskH) {
    camTaskRun = false;
    for (int i = 0; i < 100 && camTaskH; i++) delay(10);  // the task clears camTaskH as it ends
  }
  camLock();
  if (leasedFb && leasedFb != pubFb) esp_camera_fb_return(leasedFb);  // the same frame is returned only once
  leasedFb = nullptr;
  if (pubFb) { esp_camera_fb_return(pubFb); pubFb = nullptr; }
  if (heldFb) { esp_camera_fb_return(heldFb); heldFb = nullptr; }
  camUnlock();
  camTaskMode = false;
  esp_camera_deinit();
}

// Changes the frame size: restarts the camera. The target and calibration are in pixels, so the
// target is scaled to the new size and the calibration is redone (calUsable() checks its frame width).
bool changeFrameOption(int i) {
  const int oldW = frameW, oldH = frameH;
  stopCamera();
  setFrameOption(i);
  prefs.begin("solarfinder", false);
  prefs.putInt("frame", frameIdx);
  prefs.end();
  if (targetSet()) {
    cfg.targetX *= (float)frameW / oldW;
    cfg.targetY *= (float)frameH / oldH;
    saveSettings();
  }
  camOk = initCamera();
  logMsg("Frame size %s. Target scaled to match%s.", FRAME_OPTIONS[frameIdx].name,
         cal.valid && cal.frameW != frameW ? "; calibrate again before guiding" : "");
  return camOk;
}

// ---------------- Capture ----------------
static int64_t fbStartUs(const camera_fb_t* fb) {
  return (int64_t)fb->timestamp.tv_sec * 1000000LL + fb->timestamp.tv_usec;
}

// Timing, averaged over recent frames (status JSON "camMs"): waiting for the camera, detection, sharpness.
volatile float camGetMs = 0, camDetMs = 0, camSharpMs = 0;
static void avgMs(volatile float& a, int64_t us) { a = a ? a * 0.8f + us / 1000.0f * 0.2f : us / 1000.0f; }

static void camTask(void*) {
  while (camTaskRun) {
    const int64_t t0 = esp_timer_get_time();
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
    if (fb->format != PIXFORMAT_GRAYSCALE || fb->width != frameW || fb->height != frameH) {
      esp_camera_fb_return(fb);
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    const int64_t t1 = esp_timer_get_time();
    const SunResult r = detectFrame(fb->buf, frameW, frameH);
    const int64_t t2 = esp_timer_get_time();
    const int sharp = computeSharpness(fb->buf, frameW, frameH);
    avgMs(camGetMs, t1 - t0);
    avgMs(camDetMs, t2 - t1);
    avgMs(camSharpMs, esp_timer_get_time() - t2);
    camLock();
    autoExposure(r);
    camera_fb_t* old = pubFb;
    pubFb = fb;
    pubStartUs = fbStartUs(fb);
    pubSun = r;
    pubSharp = sharp;
    pubSeq++;
    if (old && old != leasedFb) esp_camera_fb_return(old);  // a leased one goes back on release
    camUnlock();
    camHurry = false;
    vTaskDelay(1);  // let the idle task run (watchdog)
    // Relaxed: the next frame when one is asked for (camHurry), within 0.2 s while the live view is open, else 3 s.
    for (int i = 0; camRelax && !camHurry && camTaskRun && i < (millis() - camViewMs < 5000 ? 10 : 150); i++) vTaskDelay(pdMS_TO_TICKS(20));
  }
  camTaskH = nullptr;
  vTaskDelete(nullptr);
}

// Copies the newest published result into the main loop's state (task mode).
static void takePublished() {
  camLock();
  if (pubSeq != frameSeq) {
    frameSeq = pubSeq;
    lastSun = pubSun;
    lastSharpness = pubSharp;
  }
  camUnlock();
}

// Grab a frame and analyse it. fresh=true: a frame whose exposure started after this call, so it
// shows the mount after it stopped moving (task mode: waits for one, up to 5 s; one-buffer mode:
// discards a frame first).
SunResult captureAndAnalyse(bool fresh) {
  SunResult r;
  if (!camOk) { r.reason = camError; return r; }
  lastPreviewMs = millis();
  if (camTaskMode) {
    if (fresh) {
      const int64_t want = esp_timer_get_time();
      const uint32_t t0 = millis();
      for (;;) {
        // Asked for on every look: the task clears it after each picture, and one begun before this call isn't new
        // enough. Asked once, a relaxed task then slept 3 s and the wait ran out ("lost the sun", 22 Dec 2026).
        camHurry = true;
        camLock();
        const bool ok = pubFb && pubStartUs > want;
        camUnlock();
        if (ok) break;
        if (millis() - t0 > 5000) { r.reason = "no new frame from the camera"; return r; }
        delay(5);
      }
    }
    takePublished();
    return lastSun;
  }
  // One buffer: hand the previous frame back first.
  if (heldFb) { esp_camera_fb_return(heldFb); heldFb = nullptr; }
  if (fresh) {
    camera_fb_t* old = esp_camera_fb_get();
    if (old) esp_camera_fb_return(old);
  }
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { r.reason = "frame capture failed"; return r; }
  if (fb->format != PIXFORMAT_GRAYSCALE || fb->width != frameW || fb->height != frameH) {
    esp_camera_fb_return(fb);
    r.reason = "unexpected frame format";
    return r;
  }
  heldFb = fb;
  frameSeq++;
  r = detectFrame(fb->buf, frameW, frameH);
  lastSharpness = computeSharpness(fb->buf, frameW, frameH);
  lastSun = r;
  autoExposure(r);
  return r;
}

// In task mode, keeps lastSun current without waiting (called every loop).
void cameraPoll() { if (camTaskMode) takePublished(); }
bool cameraOnOwnCore() { return camTaskMode; }

// The newest frame, held until releaseFrame() (for the live view and the serial snap).
const camera_fb_t* leaseFrame() {
  if (!camTaskMode) return heldFb;
  camLock();
  if (leasedFb && leasedFb != pubFb) esp_camera_fb_return(leasedFb);  // shouldn't happen: one at a time
  leasedFb = pubFb;
  camUnlock();
  return leasedFb;
}
void releaseFrame() {
  if (!camTaskMode) return;
  camLock();
  if (leasedFb && leasedFb != pubFb) esp_camera_fb_return(leasedFb);
  leasedFb = nullptr;
  camUnlock();
}
