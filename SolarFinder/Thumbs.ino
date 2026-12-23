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
#endif

constexpr uint32_t TH_POLL_MS = 3000;
constexpr int TH_MAX_W = 400, TH_MAX_H = 300;  // bigger than any ASIAIR thumbnail seen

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
  const bool raw = thRows(path, pic, w, h);
  if (!raw) for (int i = 0; i < w * h; i++) pic[i] = (uint16_t)work[i] << 8;
  const uint32_t ask = thBaseAt;  // it wasn't there at the last look
  thBase = mt; thBaseAt = t0;
  if (thMux) xSemaphoreTake(thMux, portMAX_DELAY);
  memcpy(thPic, pic, (size_t)w * h * 2);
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
bool thumbTake(MainGrid& g, int* w, int* h, uint32_t* askMs, bool* raw) {
  if (!thNew) return false;
  if (thMux) xSemaphoreTake(thMux, portMAX_DELAY);
  bool ok = g.begin(thW, thH);
  if (ok) for (int i = 0; i < thW * thH; i++) g.add(thPic[i]);
  *w = thW; *h = thH; *askMs = thAskMs; *raw = thRaw;
  thNew = false;
  if (thMux) xSemaphoreGive(thMux);
  return ok;
}

// The finder has just started holding at a new place: look straight away, so a sub saved from now on counts.
void thumbLookNow() { thLastPoll = 0; }
bool thumbWatching() { return thWant; }
const char* thumbErr() { return thErr; }
const char* thumbName() { return thName; }
