// The ASIAIR's thumbnails of saved subs, for the main camera check (ASIAIR mode, boards with PSRAM).
//
// The ASIAIR writes a small JPEG (…_thn.jpg, 244 x 160 on a 2600MC Air, already stretched) beside each sub it
// saves, on its file share "EMMC Images" (guest access): Preview\<target>\ for Preview + Save, Autorun\Light\<target>\
// for Autorun. Reading one takes well under a second and doesn't hold up the ASIAIR app (tried 9 Dec 2026, see
// tools/thumb-spike/README.md); reading the sub itself on port 4800 did.
//
// The thumbnail only says a sub was saved, and stands in if the sub can't be read: its stretch hides how bright the
// picture is. What's measured is a small picture made from about 80 rows of the sub itself (FitsRows.h; about 1 MB,
// 1 s, 22 Dec 2026), on the same share.
//
// A background task looks for a newer thumbnail every few seconds while the check wants one. Only thumbnails
// that weren't there at an earlier look count, and each comes with the time of that look (askMs), so the check
// can tell a sub saved after the finder held at a place from one saved before.

#ifndef SFT_SIM
#include "SmbMini.h"
#include "FitsRows.h"
#include "MoonLimb.h"
#endif

constexpr uint32_t TH_POLL_MS = 3000;
constexpr int TH_MAX_W = 400, TH_MAX_H = 300;  // bigger than any ASIAIR thumbnail seen

static volatile bool thNight = false;       // the Moon or a planet: the thumbnail itself, not rows of the sub
static volatile bool thPlanet = false;      // ...a planet: found in the sub's own pixels (fitsSpot)
static int thSpot = -1;                     // 1 found (thSx, thSy: thumbnail cells), 0 none there, -1 not read (under thMux)
static float thSx = 0, thSy = 0, thSr = 0;
// The patch of the sub with the Moon in it (thSpot 2). Its limb is fitted by the main loop, in thumbTake(): fitMoonLimb keeps its
// work in one place, and the finder's own frames use it too.
constexpr int TH_PATCH = 72;
static uint8_t thPatch[TH_PATCH * TH_PATCH];
static char thWhy[80] = "";       // how reading the Moon's patch went, if it needed more than one go
static float thPatchYx = 1;  // thumbnail cells down for one across, for a square of the sub
static volatile uint32_t thTookMs = 0;      // the last sub: from looking for it to done
static volatile bool thWant = false;        // the check wants thumbnails
static IPAddress thIp;
static uint16_t* thPic = nullptr;           // the newest sub, small, for the check (under thMux)
static bool thRaw = false;                  // ...from its real pixel values (else the thumbnail)
static int thW = 0, thH = 0;
static uint32_t thAskMs = 0;
static volatile bool thNew = false;
static char thName[96] = "";
static char thErr[96] = "";
static SemaphoreHandle_t thMux = nullptr;

// The worker's own state.
static bool thHaveBase = false;
static uint64_t thBase = 0;                 // the newest thumbnail's time (FILETIME) at the last look
static uint32_t thBaseAt = 0;               // when that look started: anything newer wasn't there then
static uint32_t thLastPoll = 0;
static bool thWasWanted = false;

#ifdef SFT_SIM
// The simulator stands in for the ASIAIR's share (sim_main.cpp).
bool simThumbNewest(uint64_t* mtime, char* name, size_t n);
bool simThumbRead(uint8_t* gray, int* w, int* h);
bool thumbsAvailable() { return true; }
static bool thList(uint64_t* mtime, char* path, size_t n) { return simThumbNewest(mtime, path, n); }
bool simThumbRows(uint16_t* out);
static bool thRead(const char*, uint8_t* gray, int* w, int* h) { return simThumbRead(gray, w, h); }
static bool thRows(const char*, uint16_t* out, int, int) { return simThumbRows(out); }
int simThumbSpot(float* x, float* y);
static int thSpotRead(const char*, const uint8_t*, int, int, float* x, float* y) { return simThumbSpot(x, y); }
int simThumbMoon(float* x, float* y, float* r);
static int thMoonRead(const char*, const uint8_t*, int, int, float* x, float* y, float* r) { return simThumbMoon(x, y, r); }
static void thClose() {}
#else
struct ThWifiIo : SmbIo {
  WiFiClient c;
  bool connect(const char* host, uint16_t port, uint32_t ms) override {
    IPAddress ip;
    return ip.fromString(host) ? c.connect(ip, port, (int32_t)ms) : c.connect(host, port, (int32_t)ms);
  }
  int write(const uint8_t* p, size_t n) override { return (int)c.write(p, n); }
  int read(uint8_t* p, size_t n, uint32_t ms) override {
    const uint32_t t0 = millis();
    for (;;) {
      const int av = c.available();
      if (av > 0) { const int r = c.read(p, min((size_t)av, n)); return r > 0 ? r : -1; }
      if (!c.connected()) return -1;
      if (millis() - t0 >= ms) return 0;
      delay(2);
    }
  }
  void close() override { c.stop(); }
};
static ThWifiIo thIo;
static SmbMini* thSmb = nullptr;
static uint8_t *thBuf = nullptr, *thJpg = nullptr, *thRgb = nullptr;
constexpr size_t TH_BUF = 40 * 1024, TH_JPG = 64 * 1024;
static bool thOpen = false;
static int thAutorunSkip = 0;               // Autorun\Light missing: look again now and then

bool thumbsAvailable() { return psramFound(); }

static bool thEnsureOpen() {
  if (thOpen) return true;
  char host[20]; snprintf(host, sizeof host, "%u.%u.%u.%u", thIp[0], thIp[1], thIp[2], thIp[3]);
  if (!thSmb->open(host, "EMMC Images")) {
    snprintf(thErr, sizeof thErr, "Can't read the ASIAIR's saved subs (%s)", thSmb->err());
    return false;
  }
  thOpen = true;
  return true;
}
static void thClose() { if (thSmb && thOpen) thSmb->close(); thOpen = false; }

// The newest thumbnail in Preview\<newest folder> and Autorun\Light\<newest folder>.
static bool thList(uint64_t* mtime, char* path, size_t n) {
  if (!thEnsureOpen()) return false;
  *mtime = 0; path[0] = 0;
  const char* tops[] = {"Preview", "Autorun\\Light"};
  for (int k = 0; k < 2; k++) {
    if (k == 1 && thAutorunSkip > 0) { thAutorunSkip--; continue; }
    SmbEntry d;
    if (!thSmb->newest(tops[k], "*", true, &d)) {
      if (!thSmb->err()[0] || strstr(thSmb->err(), "0xc0000034") || strstr(thSmb->err(), "0xc000003a")) {  // not there
        if (k == 1) thAutorunSkip = 20;
        continue;
      }
      snprintf(thErr, sizeof thErr, "Can't list the ASIAIR's saved subs (%s)", thSmb->err());
      thClose();
      return false;
    }
    if (!d.name[0]) continue;
    char dir[200]; snprintf(dir, sizeof dir, "%s\\%s", tops[k], d.name);
    SmbEntry f;
    if (!thSmb->newest(dir, "*_thn.jpg", false, &f)) { snprintf(thErr, sizeof thErr, "Can't list %s (%s)", dir, thSmb->err()); thClose(); return false; }
    if (f.name[0] && f.mtime > *mtime) { *mtime = f.mtime; snprintf(path, n, "%s\\%s", dir, f.name); }
  }
  return true;
}

static bool thJpegSize(const uint8_t* p, size_t n, int* w, int* h) {
  for (size_t i = 2; i + 9 < n;) {
    if (p[i] != 0xFF) return false;
    const uint8_t m = p[i + 1];
    const size_t l = p[i + 2] << 8 | p[i + 3];
    if (m >= 0xC0 && m <= 0xC3) { *h = p[i + 5] << 8 | p[i + 6]; *w = p[i + 7] << 8 | p[i + 8]; return true; }
    i += 2 + l;
  }
  return false;
}

static bool thRead(const char* path, uint8_t* gray, int* w, int* h) {
  const long n = thSmb->readFile(path, thJpg, TH_JPG);
  if (n <= 0) { snprintf(thErr, sizeof thErr, "Can't read %s (%s)", path, thSmb->err()); thClose(); return false; }
  if (!thJpegSize(thJpg, n, w, h) || *w <= 0 || *h <= 0 || *w > TH_MAX_W || *h > TH_MAX_H) {
    snprintf(thErr, sizeof thErr, "The ASIAIR's thumbnail isn't a JPEG the finder can read");
    return false;
  }
  if (!fmt2rgb888(thJpg, n, PIXFORMAT_JPEG, thRgb)) { snprintf(thErr, sizeof thErr, "The ASIAIR's thumbnail couldn't be unpacked"); return false; }
  for (int i = 0; i < *w * *h; i++) gray[i] = (thRgb[i * 3] * 77 + thRgb[i * 3 + 1] * 150 + thRgb[i * 3 + 2] * 29) >> 8;
  return true;
}

// The same picture from the sub's own pixels (the .fit beside the thumbnail). Tried again once: the ASIAIR may
// still be writing it.
static bool thRows(const char* thumb, uint16_t* out, int w, int h) {
  char path[200]; strlcpy(path, thumb, sizeof path);
  char* e = strstr(path, "_thn.jpg");
  if (!e) return false;
  strcpy(e, ".fit");
  for (int k = 0; k < 2; k++) {
    if (k) { delay(700); if (!thEnsureOpen()) return false; }
    if (fitsRows(*thSmb, path, out, w, h, thJpg, TH_JPG)) return true;
    if (thSmb->err()[0]) thClose();
  }
  return false;
}
// A planet's place in the sub, in the thumbnail's cells: each bright spot of the thumbnail is looked for in the sub's own
// pixels, and the one with the most light is the planet. 1 found, 0 none, -1 not read (in time).
static int thSpotRead(const char* thumb, const uint8_t* gray, int w, int h, float* x, float* y) {
  char path[200]; strlcpy(path, thumb, sizeof path);
  char* e = strstr(path, "_thn.jpg");
  if (!e) return -1;
  strcpy(e, ".fit");
  float xs[5], ys[5];
  const int n = thumbSpots(gray, w, h, xs, ys, 5);
  if (!n) return 0;
  const uint32_t t0 = millis();
  for (int k = 0; k < 2; k++) {
    if (k) { delay(700); if (!thEnsureOpen()) return -1; }
    uint8_t fid[16]; uint64_t size = 0;
    if (!thSmb->openFile(path, fid, &size)) { if (thSmb->err()[0]) thClose(); continue; }
    long got = 0;
    while (got < 5 * 2880) { const long g = thSmb->readAt(fid, got, thJpg + got, 5 * 2880 - got); if (g <= 0) break; got += g; }
    const FitsHead f = fitsHead(thJpg, got > 0 ? got : 0);
    bool ok = f.ok && f.bits == 16 && size >= (uint64_t)f.data + (uint64_t)f.w * f.h * 2;
    double best = 0;
    for (int i = 0; i < n && ok && best < 5e5 && millis() - t0 < 15000; i++) {
      float px = 0, py = 0;
      const double l = fitsSpotAt(*thSmb, fid, f, xs[i], ys[i], w, h, thJpg, TH_JPG, &px, &py, &ok);
      if (ok && l > best) { best = l; *x = px * w / f.w; *y = py * h / f.h; }
    }
    if (ok) thSmb->closeFile(fid); else if (thSmb->err()[0]) thClose();
    if (best > 0) return 1;
    if (ok) return millis() - t0 < 15000 ? 0 : -1;
  }
  return -1;
}
// The whole Moon in the sub: 2 with thPatch filled from the sub's own pixels round where the thumbnail is lit (x, y its
// corner and r one of its cells, thumbnail cells), -1 not all of it in the picture (then the thumbnail itself is used),
// -2 it couldn't be read (then another Preview is taken). In the thumbnail it is burnt out and its edge smeared: its centre
// came out 6 cells wrong (27 Dec 2026).
static int thMoonRead(const char* thumb, const uint8_t* gray, int w, int h, float* x, float* y, float* r) {
  char path[200]; strlcpy(path, thumb, sizeof path);
  char* e = strstr(path, "_thn.jpg");
  int x0, y0, x1, y1;
  if (!e || !thumbLit(gray, w, h, &x0, &y0, &x1, &y1)) return -1;
  if (x0 < 3 || y0 < 3 || x1 > w - 4 || y1 > h - 4 || x1 - x0 < 4 || y1 - y0 < 4) return -1;  // not all of it in the picture, or a speck
  strcpy(e, ".fit");
  constexpr int N = TH_PATCH;
  int res = -2, next = 0, sky = -1, tries = 0;
  char why[40] = "";
  const uint32_t t0 = millis();
  // The garden's Wi-Fi can stall for seconds: connect again and carry on from the same row.
  for (int k = 0; k < 8 && res < 0 && millis() - t0 < 40000; k++) {
    tries = k + 1;
    if (k) { delay(700); if (!thEnsureOpen()) { strlcpy(why, thSmb->err(), sizeof why); continue; } }
    uint8_t fid[16]; uint64_t size = 0;
    if (!thSmb->openFile(path, fid, &size)) { strlcpy(why, thSmb->err()[0] ? thSmb->err() : "not there", sizeof why); if (thSmb->err()[0]) thClose(); continue; }
    long got = 0;
    while (got < 5 * 2880) { const long g = thSmb->readAt(fid, got, thJpg + got, 5 * 2880 - got); if (g <= 0) break; got += g; }
    const FitsHead f = fitsHead(thJpg, got > 0 ? got : 0);
    if (f.ok && f.bits == 16 && size >= (uint64_t)f.data + (uint64_t)f.w * f.h * 2) {
      const float cx = 0.5f * (x0 + x1 + 1) * THUMB_X * f.w / w, cy = 0.5f * (y0 + y1 + 1) * THUMB_Y * f.h / h;
      const int side = (int)(1.7f * (max(x1 - x0, y1 - y0) + 3) * f.w / w) & ~1;
      const int px = (int)(cx - side / 2) & ~1, py = (int)(cy - side / 2) & ~1;
      if (fitsPatch(*thSmb, fid, f, px, py, side, N, thJpg, TH_JPG, thPatch, &next, &sky)) {
        thSmb->closeFile(fid);
        *x = (float)px * w / f.w; *y = (float)py * h / f.h; *r = (float)side / N * w / f.w;
        thPatchYx = ((float)h / f.h) / ((float)w / f.w);
        res = 2;
        break;
      }
    }
    strlcpy(why, thSmb->err()[0] ? thSmb->err() : "not all of it saved yet", sizeof why);
    if (thSmb->err()[0]) thClose(); else thSmb->closeFile(fid);
  }
  if (tries > 1) snprintf(thWhy, sizeof thWhy, "%d goes, row %d of %d, last: %s", tries, next, N, why);
  return res;
}
#endif

// One look: is there a thumbnail newer than the last one? If so, read it and hand it to the check.
static void thStep(uint8_t* work, uint16_t* pic) {
  const uint32_t t0 = millis();
  uint64_t mt = 0; char path[200];
  if (!thList(&mt, path, sizeof path)) return;
  thErr[0] = 0;
  if (!thHaveBase) { thHaveBase = true; thBase = mt; thBaseAt = t0; return; }
  if (!path[0] || mt <= thBase) { thBaseAt = t0; return; }
  int w = 0, h = 0;
  if (!thRead(path, work, &w, &h)) return;
  const bool raw = !thNight && thRows(path, pic, w, h);
  float sx = 0, sy = 0, sr = 1;
  const int spot = !thNight ? -1 : thPlanet ? thSpotRead(path, work, w, h, &sx, &sy) : thMoonRead(path, work, w, h, &sx, &sy, &sr);
  thTookMs = millis() - t0;
  if (!raw) for (int i = 0; i < w * h; i++) pic[i] = (uint16_t)work[i] << 8;
  const uint32_t ask = thBaseAt;  // it wasn't there at the last look
  thBase = mt; thBaseAt = t0;
  if (thMux) xSemaphoreTake(thMux, portMAX_DELAY);
  memcpy(thPic, pic, (size_t)w * h * 2);
  thSpot = spot; thSx = sx; thSy = sy; thSr = sr;
  thRaw = raw; thW = w; thH = h; thAskMs = ask; thNew = true;
  const char* s = strrchr(path, '\\');
  strlcpy(thName, s ? s + 1 : path, sizeof thName);
  if (thMux) xSemaphoreGive(thMux);
}

#ifndef SFT_SIM
static void thTask(void*) {
  uint8_t* work = (uint8_t*)heap_caps_malloc(TH_MAX_W * TH_MAX_H, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint16_t* pic = (uint16_t*)heap_caps_malloc(TH_MAX_W * TH_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  for (;;) {
    if (!thWant) {
      if (thWasWanted) { thClose(); thWasWanted = false; }
      delay(200);
      continue;
    }
    if (!thWasWanted) { thWasWanted = true; thHaveBase = false; thLastPoll = 0; }
    if (thLastPoll && millis() - thLastPoll < TH_POLL_MS) { delay(100); continue; }
    thLastPoll = millis();
    if (work && pic) thStep(work, pic);
  }
}
#endif

static bool thInit() {
  if (thPic) return true;
  if (!thumbsAvailable()) return false;
#ifdef SFT_SIM
  thPic = (uint16_t*)malloc(TH_MAX_W * TH_MAX_H * 2);
  return thPic != nullptr;
#else
  const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  thPic = (uint16_t*)heap_caps_malloc(TH_MAX_W * TH_MAX_H * 2, caps);
  thBuf = (uint8_t*)heap_caps_malloc(TH_BUF, caps);
  thJpg = (uint8_t*)heap_caps_malloc(TH_JPG, caps);
  thRgb = (uint8_t*)heap_caps_malloc(TH_MAX_W * TH_MAX_H * 3, caps);
  if (!thPic || !thBuf || !thJpg || !thRgb) { strlcpy(thErr, "Out of memory for the ASIAIR's thumbnails", sizeof thErr); return false; }
  thSmb = new SmbMini(thIo, thBuf, TH_BUF);
  thMux = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(thTask, "thumbs", 12288, nullptr, 1, nullptr, 0);
  return true;
#endif
}

// The check: watch for new thumbnails (on) or stop (off; the next watch starts from what's there then).
void thumbWatch(bool on, IPAddress ip) {
  if (on && !thInit()) return;
  if (on) thIp = ip;
  thWant = on;
#ifdef SFT_SIM
  if (!on) { thWasWanted = false; return; }
  if (!thWasWanted) { thWasWanted = true; thHaveBase = false; thLastPoll = 0; }
  if (!thLastPoll || millis() - thLastPoll >= TH_POLL_MS) {
    thLastPoll = millis();
    static uint8_t work[TH_MAX_W * TH_MAX_H];
    static uint16_t pic[TH_MAX_W * TH_MAX_H];
    thStep(work, pic);
  }
#endif
}

// A new sub, if one has come: copied into the grid (16-bit levels). raw: real pixel values. askMs: see above.
bool thumbTake(MainGrid& g, int* w, int* h, uint32_t* askMs, bool* raw, int* spot, float* sx, float* sy, float* sr) {
  if (!thNew) return false;
  if (thMux) xSemaphoreTake(thMux, portMAX_DELAY);
  bool ok = g.begin(thW, thH, thNight ? MV_NIGHT_GRID : MV_GRID);
  if (ok) for (int i = 0; i < thW * thH; i++) g.add(thPic[i]);
  *w = thW; *h = thH; *askMs = thAskMs; *raw = thRaw; *spot = thSpot; *sx = thSx; *sy = thSy; *sr = thSr;
  if (thSpot == 2) {
    const MoonLimbResult m = fitMoonLimb(thPatch, TH_PATCH, TH_PATCH, 0);
    const bool good = m.found && m.r > 0.15f * TH_PATCH && m.r < 0.45f * TH_PATCH;
    *spot = good ? 1 : -2;
    if (good) { *sx = thSx + m.x * thSr; *sy = thSy + m.y * thSr * thPatchYx; *sr = m.r * thSr; }
  }
  thNew = false;
  if (thMux) xSemaphoreGive(thMux);
  return ok;
}

const char* thumbWhy() { static char s[80]; strlcpy(s, thWhy, sizeof s); thWhy[0] = 0; return s; }
float thumbTookS() { return thTookMs / 1000.0f; }
void thumbNight(bool on, bool planet) { thNight = on; thPlanet = planet; }

// The finder has just started holding at a new place: look straight away, so a sub saved from now on counts.
void thumbLookNow() { thLastPoll = 0; }
bool thumbWatching() { return thWant; }
const char* thumbErr() { return thErr; }
const char* thumbName() { return thName; }
