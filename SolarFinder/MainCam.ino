// Main camera check (first-time setup, and "Check with my main camera" later).
//
// The finder holds the Sun on its own target; the question is whether the main camera sees it there.
//   - Every mount: the page asks "Is the Sun in your main camera's picture?" and the user's answer decides.
//   - ASIAIR mode, as well (boards with PSRAM): the finder looks at the thumbnail the ASIAIR saves with each
//     saved sub (Thumbs.ino), so a Preview + Save lets it see the Sun, save the target and offer to centre it.
//     (Until 9 Dec 2026 it read the sub itself on port 4800; that held up the ASIAIR app: MC_READ_SUBS.)
//   - Visual (any mount): the page asks whether the Sun is in the eyepiece; once it is, the user centres
//     it with the arrows (framing) and presses Done, which saves the target.
// Any Sun in the sub is success: the target is saved. No Sun: the finder walks the main scope round in
// a widening square spiral (steps small enough that the disc can't slip between them), checking a sub
// at each step, out to MC_SEARCH_ARCMIN. First-time calibration (ASIAIR, when the disc or enough of its
// edge is visible): one small test move shows how the main camera is turned against the finder (taken
// as not mirrored until a later sub says otherwise), then a move puts the Sun in the middle, checked with
// the next sub: three subs in all when the camera isn't mirrored. Each sub refines the map. Cropped
// subs (Focus or Video mode's small area, smaller than the biggest sub seen) only prove the Sun is in
// view: the crop needn't be in the middle of the sensor, so they're never used to aim.
// It's only as accurate as the finder's mounting: if the bracket shifts, Check main camera again.
// "Frame your shot" then moves the target a little at a time (onto the limb, say), and Save keeps it.
//
// Port 4800, as air-control (MIT, github.com/cpius/air-control) describes it: JSON lines in
// ({"id":0,"method":"get_current_img"}), and replies of an 80-byte big-endian header (magic 963,
// length at 6, big-endian flag at 12, id at 15, width at 16, height at 18) then the payload: 16-bit
// pixels, sometimes in a ZIP. Seen on a real one (a 2600MC Air, 9 Dec 2026): a "server connected!" reply (id 1)
// on connecting; a full 6248x4176 sub as one ZIP64 member "raw_data" (deflated, sizes after the data), 20 MB for
// 52 MB of little-endian pixels (flag 0), sent in 1.8 s to a Mac. A test_connection every few seconds keeps the link open.
// NOT YET TRIED ON A REAL ASIAIR.

#include "MainView.h"
#include "FitsRows.h"
#if __has_include(<miniz.h>)
#include <miniz.h>
#include <esp_wifi.h>
#define MC_INFLATE 1
#endif

constexpr uint16_t MAIN_IMG_PORT = 4800;
// Off: the check doesn't read the ASIAIR's subs; every mount answers Yes / No on the page. Tried 9 Dec 2026 on
// the desk: while the finder reads (a full sub is 20 MB, a minute or more each over WiFi) the ASIAIR app can't
// show its own sub, so it sits loading. Kept for "subtest" and for a later look at the ASIAIR's thumbnails.
#ifndef MC_READ_SUBS
#define MC_READ_SUBS 0
#endif
constexpr uint32_t MC_BG_MS = 10 * 60000;    // after a Yes: look at saved subs this long, to offer centring
constexpr uint32_t MC_BEAT_MS = 3000;        // test_connection this often
constexpr uint32_t MC_POLL_MS = 2500;        // ask for the last sub this often while waiting for a new one
constexpr uint32_t MC_REPLY_TIMEOUT_MS = 30000;  // with nothing arriving
constexpr uint32_t MC_CONT_MS = 15000;       // two new subs closer than this: the ASIAIR is taking them on its own
constexpr float MC_SEARCH_ARCMIN = 60;       // how far from the finder's target the spiral goes
constexpr float MC_CENTRE_TOL = 0.08f;       // centred: never further out than this share of the sub's shorter side,
constexpr float MC_CENTRE_SUN = 0.1f;        // and within this share of the Sun's radius (1.6') when the finder gets the subs by itself,
constexpr float MC_CENTRE_SUN_ASK = 0.25f;   // or this (4') when the user takes each one. (Until 22 Dec 2026 only the 8%: 16' on an
                                             // APS-C camera at 660 mm, so a Sun 5' out counted as centred.)
constexpr float MC_CENTRE_SUN_NEAR = 0.35f;  // the check after Find leaves the Sun alone within this (5.7'; owner: 5.3' is fine). Once it
                                             // does move, it goes for the middle, as Check main camera always does.
constexpr uint32_t MC_QUIET_MS = 90000;      // the check after Find: no Preview read in this long, leave it
// While holding, it looks again: the finder's bracket gives a little as the scope turns (3.7' and 5' in an hour, 22 Dec 2026).
constexpr uint32_t MC_AGAIN_FIRST_MS = 5 * 60000, MC_AGAIN_MS = 15 * 60000;
constexpr int MC_CENTRE_TRIES = 4;           // centring moves after the test move
constexpr int MC_MAX_OBS = 8;

// ---------------- Reading subs from the ASIAIR (port 4800) ----------------
static WiFiClient mcC;
enum class McRdSt : uint8_t { HDR, SKIP, ZHDR, ZSKIP, DATA };
struct McRead {
  McRdSt st = McRdSt::HDR;
  uint8_t hdr[80]; int hn = 0;
  uint32_t left = 0;           // payload bytes still to come
  bool zip = false, big = true, stored = false;
  int bpp = 2;
  uint8_t zh[30]; int zn = 0; uint32_t zskip = 0;
  uint8_t carry = 0; bool haveCarry = false;
  uint32_t hash = 0, hashPos = 0, lastHash = 0;
  bool waiting = false;        // a get_current_img is out
  uint32_t reqMs = 0, beatMs = 0, doneMs = 0;
  uint32_t askMs = 0;          // when the get_current_img for the sub coming in was sent
  char note[48] = "";          // a short text reply ("there is no image now")
  int noteN = 0;
#ifdef MC_INFLATE
  tinfl_decompressor* inf = nullptr;
  uint8_t* dict = nullptr;
  size_t dictOfs = 0;
#endif
} rd;
MainGrid mcGrid;      // the last sub, as a coarse grid (also for the page's thumbnail)
MainView mcView;
static int mcSubW = 0, mcSubH = 0;
static int mcFullW = 0, mcFullH = 0;  // the biggest sub seen since start-up: smaller ones are cropped
static float mcDarkRef = 0;
static bool mcRaw = false;            // the last sub came as real pixel values, not the ASIAIR's stretched thumbnail
static uint32_t mcSubsRead = 0;
static char mcReadErr[96] = "";

static uint16_t be16(const uint8_t* p) { return p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void mcReadClose() {
  shootStop();
  thumbWatch(false, IPAddress());
  mcC.stop();
  rd.st = McRdSt::HDR; rd.hn = 0; rd.waiting = false;
#ifdef MC_INFLATE
  free(rd.inf); rd.inf = nullptr;
  free(rd.dict); rd.dict = nullptr;
#endif
}

static void mcPixels(const uint8_t* p, size_t n) {
  if (rd.bpp == 1) { for (size_t i = 0; i < n; i++) mcGrid.add((uint16_t)p[i] << 8); return; }
  size_t i = 0;
  if (rd.haveCarry && n) {
    mcGrid.add(rd.big ? (rd.carry << 8 | p[0]) : (p[0] << 8 | rd.carry));
    rd.haveCarry = false; i = 1;
  }
  if (rd.big) for (; i + 1 < n; i += 2) mcGrid.add(p[i] << 8 | p[i + 1]);
  else for (; i + 1 < n; i += 2) mcGrid.add(p[i + 1] << 8 | p[i]);
  if (i < n) { rd.carry = p[i]; rd.haveCarry = true; }
}

static bool mcBadRead();
static int mcBadReads = 0;  // Previews of the Moon that couldn't be measured, this wait
static void mcOnSub();  // a whole new sub has been read

// The pixel data of an image payload (after any ZIP header): raw, or deflated.
static bool mcData(const uint8_t* p, size_t n) {
  if (!rd.zip || rd.stored) { mcPixels(p, n); return true; }
#ifdef MC_INFLATE
  while (true) {
    size_t inSz = n, outSz = TINFL_LZ_DICT_SIZE - rd.dictOfs;
    const tinfl_status s = tinfl_decompress(rd.inf, p, &inSz, rd.dict, rd.dict + rd.dictOfs, &outSz, TINFL_FLAG_HAS_MORE_INPUT);
    if (outSz) { mcPixels(rd.dict + rd.dictOfs, outSz); rd.dictOfs = (rd.dictOfs + outSz) & (TINFL_LZ_DICT_SIZE - 1); }
    p += inSz; n -= inSz;
    if (s < TINFL_STATUS_DONE) { strlcpy(mcReadErr, "The ASIAIR's sub couldn't be unpacked", sizeof(mcReadErr)); return false; }
    if (s == TINFL_STATUS_DONE) return true;
    if (!n && s == TINFL_STATUS_NEEDS_MORE_INPUT) return true;
  }
#else
  strlcpy(mcReadErr, "The ASIAIR sent a packed sub this build can't unpack", sizeof(mcReadErr));
  return false;
#endif
}

// One run of payload bytes.
static bool mcPayload(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++, rd.hashPos++)
    if (rd.hashPos % 997 == 0) rd.hash = (rd.hash ^ p[i]) * 16777619u;
  while (n) {
    switch (rd.st) {
      case McRdSt::SKIP:
        if (rd.noteN < (int)sizeof(rd.note) - 1) {
          const size_t k = min(n, sizeof(rd.note) - 1 - rd.noteN);
          memcpy(rd.note + rd.noteN, p, k); rd.noteN += k; rd.note[rd.noteN] = 0;
        }
        return true;
      case McRdSt::ZHDR: {
        const size_t k = min(n, (size_t)(30 - rd.zn));
        memcpy(rd.zh + rd.zn, p, k); rd.zn += k; p += k; n -= k;
        if (rd.zn < 30) return true;
        if (le32(rd.zh) != 0x04034b50) { strlcpy(mcReadErr, "The ASIAIR's sub isn't a ZIP it knows", sizeof(mcReadErr)); return false; }
        const uint16_t method = le16(rd.zh + 8);
        const uint32_t usize = le32(rd.zh + 22);
        // The ASIAIR (9 Dec 2026, a 2600MC Air) streams a ZIP64 member: size 0xFFFFFFFF here, the real one after the
        // data. 0 or that: its 16-bit subs.
        if (mcSubW && mcSubH) rd.bpp = usize == 0 || usize == 0xFFFFFFFFu || usize >= (uint32_t)mcSubW * mcSubH * 2 ? 2 : 1;
        rd.stored = method == 0;
        if (method != 0 && method != 8) { strlcpy(mcReadErr, "The ASIAIR's sub is packed a way it can't read", sizeof(mcReadErr)); return false; }
        rd.zskip = le16(rd.zh + 26) + le16(rd.zh + 28);
        rd.st = McRdSt::ZSKIP;
#ifdef MC_INFLATE
        if (!rd.stored) {
          if (!rd.inf) rd.inf = (tinfl_decompressor*)malloc(sizeof(tinfl_decompressor));
          if (!rd.dict) rd.dict = (uint8_t*)malloc(TINFL_LZ_DICT_SIZE);
          if (!rd.inf || !rd.dict) { strlcpy(mcReadErr, "Out of memory unpacking the sub", sizeof(mcReadErr)); return false; }
          tinfl_init(rd.inf);
          rd.dictOfs = 0;
        }
#endif
        break;
      }
      case McRdSt::ZSKIP: {
        const size_t k = min(n, (size_t)rd.zskip);
        rd.zskip -= k; p += k; n -= k;
        if (!rd.zskip) rd.st = McRdSt::DATA;
        break;
      }
      case McRdSt::DATA:
        // A ZIP's first member is the picture; once the grid is full the rest (its directory) is skipped.
        if (rd.zip && mcGrid.full()) return true;
        return mcData(p, n);
      default: return true;
    }
  }
  return true;
}

static void mcBeginPayload() {
  const uint32_t len = be32(rd.hdr + 6);
  const int id = rd.hdr[15], w = be16(rd.hdr + 16), h = be16(rd.hdr + 18);
  rd.left = len;
  rd.hash = 2166136261u ^ len; rd.hashPos = 0;
  rd.noteN = 0; rd.note[0] = 0;
  rd.haveCarry = false;
  if (id == 1 || w == 0 || h == 0 || len < 64) { rd.st = McRdSt::SKIP; return; }
  mcSubW = w; mcSubH = h;
  rd.big = rd.hdr[12] != 0;
  rd.bpp = len >= (uint32_t)w * h * 2 ? 2 : 1;  // raw; a ZIP's own header says
  rd.zip = false; rd.stored = false; rd.zn = 0;
  if (!mcGrid.begin(w, h)) { strlcpy(mcReadErr, "Out of memory for the sub", sizeof(mcReadErr)); rd.st = McRdSt::SKIP; return; }
  rd.st = McRdSt::DATA;  // the first bytes decide: "PK" is a ZIP
}

// Reads what has arrived, for a few ms at most, so the finder keeps working.
[[maybe_unused]] static void mcReadPollPort(bool want) {
  const uint32_t now = millis();
  if (!mcC.connected()) {
    if (!airMode() || !(uint32_t)airIp()) return;
    static uint32_t lastTry = 0;
    if (lastTry && now - lastTry < 5000) return;
    lastTry = now;
    mcReadClose();
    if (!mcC.connect(airIp(), MAIN_IMG_PORT, 2000)) {
      snprintf(mcReadErr, sizeof(mcReadErr), "No answer from the ASIAIR's image port (%u)", MAIN_IMG_PORT);
      return;
    }
    mcReadErr[0] = 0;
    rd.beatMs = now;
    rd.doneMs = 0;
  }
  if (now - rd.beatMs >= MC_BEAT_MS) { rd.beatMs = now; mcC.printf("{\"id\":1,\"method\":\"test_connection\"}\r\n"); }
  if (want && !rd.waiting && (!rd.doneMs || now - rd.doneMs >= MC_POLL_MS)) {
    mcC.printf("{\"id\":0,\"method\":\"get_current_img\"}\r\n");
    rd.waiting = true; rd.reqMs = now; rd.askMs = now;
  }
  if (rd.waiting && now - rd.reqMs > MC_REPLY_TIMEOUT_MS) {
    strlcpy(mcReadErr, "The ASIAIR didn't send the sub", sizeof(mcReadErr));
    mcReadClose();
    return;
  }
  static uint8_t buf[2048];
  const uint32_t t0 = millis();
  while (millis() - t0 < 15) {
    const int av = mcC.available();
    if (av <= 0) break;
    if (rd.st == McRdSt::HDR) {
      while (rd.hn < 80 && mcC.available() > 0) rd.hdr[rd.hn++] = (uint8_t)mcC.read();
      if (rd.hn < 80) break;
      rd.hn = 0;
      if (be16(rd.hdr) != 963) { strlcpy(mcReadErr, "The ASIAIR's image port sent something unexpected", sizeof(mcReadErr)); mcReadClose(); return; }
      mcBeginPayload();
      if (!rd.left) { rd.st = McRdSt::HDR; continue; }
      continue;
    }
    const int n = mcC.read(buf, min((uint32_t)sizeof(buf), min((uint32_t)av, rd.left)));
    if (n <= 0) break;
    rd.reqMs = millis();  // still arriving: the timeout is for a stalled sub, not a slow one (a full 2600 sub is 20 MB)
    if (rd.st == McRdSt::DATA && !rd.hashPos && n >= 2 && buf[0] == 'P' && buf[1] == 'K') { rd.zip = true; rd.st = McRdSt::ZHDR; }
    if (!mcPayload(buf, n)) { mcGrid.end(); mcReadClose(); return; }
    rd.left -= n;
    if (rd.left) continue;
    // The whole payload is in.
    const bool image = rd.st != McRdSt::SKIP;
    rd.st = McRdSt::HDR;
    if (!image) {
      if (rd.note[0] && rd.waiting) { rd.waiting = false; rd.doneMs = millis(); }  // "there is no image now"
      continue;
    }
    rd.waiting = false; rd.doneMs = millis();
    if (!mcGrid.full()) { strlcpy(mcReadErr, "The ASIAIR's sub was shorter than its size", sizeof(mcReadErr)); continue; }
    if (rd.hash == rd.lastHash) continue;  // the same sub as last time
    rd.lastHash = rd.hash;
    mcSubsRead++;
    if (mcSubW * mcSubH > mcFullW * mcFullH) { mcFullW = mcSubW; mcFullH = mcSubH; }
    mcView = mainAnalyse(mcGrid, mcDarkRef);
    if (mcView.kind == MainKind::DARK) mcDarkRef = mcDarkRef > 0 ? min(mcDarkRef, mcView.med) : mcView.med;
    mcOnSub();
  }
}

// The check's source of subs: the ASIAIR's thumbnails of saved subs (or, with MC_READ_SUBS, its port 4800).
static void mcReadPoll(bool want) {
#if MC_READ_SUBS
  mcReadPollPort(want);
#else
  (void)want;
  if (!airMode() || visualUse || !(uint32_t)airIp()) return;
  thumbWatch(true, airIp());
  strlcpy(mcReadErr, thumbErr(), sizeof(mcReadErr));
  int w = 0, h = 0; uint32_t ask = 0; bool raw = false;
  int spot = -1; float sx = 0, sy = 0, sr = 1;
  if (!thumbTake(mcGrid, &w, &h, &ask, &raw, &spot, &sx, &sy, &sr)) return;
  if (spot == -2 && mcBadRead()) return;
  mcRaw = raw;
  mcSubW = w; mcSubH = h; rd.askMs = ask;
  mcSubsRead++;
  if (mcSubW * mcSubH > mcFullW * mcFullH) { mcFullW = mcSubW; mcFullH = mcSubH; }
  mcView = findBody == SkyBody::SUN ? mainAnalyseSub(mcGrid, raw) : mainAnalyseNight(mcGrid, isPlanet(findBody));
  if (findBody != SkyBody::SUN && !raw) { mcView.cx *= THUMB_X; mcView.cy *= THUMB_Y; mcView.r *= 0.98f; }  // the thumbnail isn't the whole sub
  if (findBody != SkyBody::SUN && spot >= 0) {  // found in the sub's own pixels: specks in the thumbnail don't matter
    mcView = MainView();
    mcView.kind = spot ? MainKind::DISC : MainKind::DARK;
    mcView.cx = sx; mcView.cy = sy; mcView.r = sr;
    mcView.why = !isPlanet(findBody) ? "the whole Moon is in the picture" : spot ? "the planet is in the picture" : "no clear planet in the picture";
  }
  logMsg("Main camera: saved sub %s%s, read in %.1f s.", thumbName(), raw || spot >= 0 ? "" : " (thumbnail only)", thumbTookS());
  if (const char* y = thumbWhy(); y[0]) logMsg("Main camera: reading the sub took %s.", y);
  if (mcView.kind != MainKind::DARK && mcView.kind != MainKind::NONE) shootLearn(expFromName(thumbName()));
  mcOnSub();
#endif
}
static bool mcReading() { return mcC.connected() || thumbWatching(); }

// Bench test over USB ("subtest IP"): reads the ASIAIR's last sub once, the same way, and says how long it took.
// Read only: test_connection and get_current_img, never an exposure. Blocks; use with the finder stopped.
void mcSubTest(const char* host, bool pauseCam) {
  IPAddress ip;
  if (!ip.fromString(host)) { Serial.println("subtest: give the ASIAIR's IP address"); return; }
  mcReadClose();
  wifi_ps_type_t ps = WIFI_PS_NONE; esp_wifi_get_ps(&ps);
  Serial.printf("subtest: Wi-Fi mode %d, power save %d, RSSI %d dBm, channel %d, camera %s\n", (int)WiFi.getMode(), (int)ps,
                (int)WiFi.RSSI(), (int)WiFi.channel(), pauseCam ? "paused" : "running");
  if (pauseCam) camLock();
  WiFiClient c;
  if (!c.connect(ip, MAIN_IMG_PORT, 3000)) { if (pauseCam) camUnlock(); Serial.printf("subtest: no answer on port %u\n", MAIN_IMG_PORT); return; }
  c.printf("{\"id\":1,\"method\":\"test_connection\"}\r\n{\"id\":0,\"method\":\"get_current_img\"}\r\n");
  const uint32_t t0 = millis();
  uint32_t last = t0, got = 0, beat = t0, shown = t0, inMs = 0;
  static uint8_t buf[2048];
  bool image = false, ok = true;
  rd.st = McRdSt::HDR; rd.hn = 0;
  while (millis() - last < 15000 && millis() - t0 < 20000) {  // a bench measure: 20 s at most
    if (millis() - beat >= MC_BEAT_MS) { beat = millis(); c.printf("{\"id\":1,\"method\":\"test_connection\"}\r\n"); }
    const int av = c.available();
    if (av <= 0) { if (!c.connected()) break; delay(1); continue; }
    last = millis();
    if (rd.st == McRdSt::HDR) {
      while (rd.hn < 80 && c.available() > 0) rd.hdr[rd.hn++] = (uint8_t)c.read();
      if (rd.hn < 80) continue;
      rd.hn = 0;
      if (be16(rd.hdr) != 963) { Serial.println("subtest: not the image port format"); ok = false; break; }
      mcBeginPayload();
      image = rd.st != McRdSt::SKIP;
      if (image) Serial.printf("subtest: header after %lu ms: %u bytes, %dx%d\n", (unsigned long)(millis() - t0), (unsigned)rd.left, mcSubW, mcSubH);
      if (!rd.left) rd.st = McRdSt::HDR;
      continue;
    }
    const int n = c.read(buf, min((uint32_t)sizeof(buf), min((uint32_t)av, rd.left)));
    if (n <= 0) continue;
    if (rd.st == McRdSt::DATA && !rd.hashPos && n >= 2 && buf[0] == 'P' && buf[1] == 'K') { rd.zip = true; rd.st = McRdSt::ZHDR; }
    const uint32_t u0 = millis();
    if (ok && !mcPayload(buf, n)) { Serial.printf("subtest: %s\n", mcReadErr); ok = false; }
    inMs += millis() - u0;
    got += n;
    if (millis() - shown >= 5000) {
      shown = millis();
      Serial.printf("subtest: %u bytes after %lu ms (%lu ms unpacking), %d rows of %d\n", (unsigned)got, (unsigned long)(shown - t0),
                    (unsigned long)inMs, mcGrid.y, mcSubH);
    }
    rd.left -= n;
    if (rd.left) continue;
    rd.st = McRdSt::HDR;
    if (image) break;
  }
  const uint32_t ms = millis() - t0;
  c.stop();
  if (pauseCam) camUnlock();
  if (!image || rd.left) { Serial.printf("subtest: stopped after %lu ms: %u bytes (%.0f KB/s)\n", (unsigned long)ms, (unsigned)got, got / 1.024 / max(1ul, (unsigned long)ms)); mcGrid.end(); mcReadClose(); return; }
  const MainView v = mainAnalyse(mcGrid, 0);
  Serial.printf("subtest: %u bytes in %lu ms (%.2f MB/s), zipped %d, %d bytes/px, grid full %d\n", (unsigned)got, (unsigned long)ms,
                got / 1048.576 / max(1ul, (unsigned long)ms), rd.zip, rd.bpp, mcGrid.full());
  Serial.printf("subtest: %s (%s), levels %.0f / %.0f / %.0f, disc %.0f, %.0f r %.0f; heap %u\n", mainKindName(v.kind), v.why,
                v.lo, v.med, v.hi, v.cx, v.cy, v.r, (unsigned)ESP.getFreeHeap());
  mcGrid.end();
  mcReadClose();
}

// ---------------- The check ----------------
struct McRun {
  McSt st = McSt::OFF;
  bool autoSrc = false;   // reading subs from the ASIAIR
  bool cont = false;      // ...which is taking them on its own
  float t0x = 0, t0y = 0; // the target the check started from (finder px)
  float ox = 0, oy = 0;   // the offset from it now (finder px)
  float bx = 0, by = 0;   // the last offset where the main camera saw the Sun
  int spiral = 0;         // spiral steps taken
  int phase = 0;          // 0 looking, 1 test move, 2 centring
  int tries = 0;
  float step = 0;         // test move (finder px)
  float ofx[MC_MAX_OBS], ofy[MC_MAX_OBS], scx[MC_MAX_OBS], scy[MC_MAX_OBS];  // offset -> Sun's centre in the sub
  int nObs = 0;
  int healed = 0;         // times an early reading was dropped (a speck taken for the planet)
  float m[4] = {0, 0, 0, 0};  // main-camera px per finder px: [m0 m1; m2 m3]
  bool mOk = false;       // the map is known both ways (or proven by centring), for framing in picture terms
  uint32_t holdAt = 0, askedAt = 0, lastSubAt = 0;
  bool asked = false;     // manual: the page is asking the question
  bool newSub = false;
  int subsThisWait = 0;
  bool autoArmed = false;
  bool hand = false;      // visual: centring by eye with the arrows
  bool told = false;      // first-time setup on the Moon or a planet: the user says what the main camera (or eyepiece) shows
  bool bg = false;        // ASIAIR, after the user's Yes: still reading subs, to offer centring
  uint32_t bgSince = 0;
  bool errShown = false;  // the page shows a reading error
  bool quiet = false;     // the check that follows each Find (target already saved): never searches or asks
  bool again = false;     // a look again while holding: if it can't be done now, nothing changes and nobody is bothered
  bool centred = false;   // seen in the main camera's middle
  bool warn = false;      // ...and couldn't be done: the page says why while holding
  bool offer = false;     // a sub showed the Sun off the middle: the page offers to centre it
  float offR = 0;         // the Sun's radius in that sub (main px)
  bool shoot = false;     // the finder is taking the Preview itself (MountAirShoot.ino, with the user's key)
  bool ownShot = false;   // ...and has saved it: the next new thumbnail is that Preview, taken here
  bool ownDefault = false; // ...at the starting exposure (nothing learned yet)
  // The edge search: a close-up camera sees only part of the Sun, so its centre is worked out from the edge.
  bool canShoot = false;  // the finder takes the Previews itself (or they come on their own): several more are no trouble
  float ebx = 0, eby = 0; // an offset with the Sun in the middle of the picture: the ways out to the edge start here
  float sox = 0, soy = 0; // where the Sun was first seen: kept if the search doesn't work out
  float ecx = 0, ecy = 0; // the best guess so far of the offset that puts the Sun's centre in the middle
  int ray = -1;           // the way out being tried (0..2), -1: finding a start inside the Sun
  float rIn = 0, rOut = 0, rAt = 0;  // on it: the furthest place on the Sun, the nearest on the sky (0: none), here
  int eSteps = 0;
  int nEdge = 0;
  float eox[4], eoy[4], enx[4], eny[4], ein[4], er[4];  // offset; the way to the Sun's centre, middle to edge, radius (sub px)
  char msg[180] = "";
} mc;

static const char* mcStName(McSt s) {
  switch (s) {
    case McSt::HOLD: return "hold";
    case McSt::SUB: return "sub";
    case McSt::DONE: return "done";
    case McSt::FAIL: return "fail";
    case McSt::FRAME: return "frame";
    default: return "off";
  }
}

bool mcSteering() { return mc.st == McSt::HOLD || mc.st == McSt::SUB || mc.st == McSt::FRAME; }
float mcTargetX() { return mc.t0x + mc.ox; }
float mcTargetY() { return mc.t0y + mc.oy; }

// The check's words are the Sun's: on a Moon or planet run they name that instead.
static void mcBodyWords(char* s, size_t n) {
  if (findBody == SkyBody::SUN) return;
  String t(s);
  t.replace("The Sun", bodyTheUc()); t.replace("the Sun", bodyThe()); t.replace("No Sun", String("No ") + bodyUc()); t.replace("no clear Sun", String("no clear ") + bodyUc());
  strlcpy(s, t.c_str(), n);
}

static void mcSay(const char* fmt, ...) {
  va_list a; va_start(a, fmt); vsnprintf(mc.msg, sizeof(mc.msg), fmt, a); va_end(a);
  mcBodyWords(mc.msg, sizeof(mc.msg));
}

// Moves the finder's target (the mount follows), keeping the Sun well inside the finder's picture.
static void mcSetOffset(float x, float y) {
  const float m = expectedDiamPx() + 2;
  mc.ox = constrain(mc.t0x + x, m, frameW - 1 - m) - mc.t0x;
  mc.oy = constrain(mc.t0y + y, m, frameH - 1 - m) - mc.t0y;
  centredCount = 0;
  holdSinceMs = 0;
  mc.st = McSt::HOLD;
  mc.newSub = false;
}

static void mcSucceed(const char* how) {
  mc.st = McSt::DONE;
  mcSay("%s", how);
  // At night, never first centred: nothing learned about where the main camera points, so nothing to save.
  // Nor when centring ran out of tries with it still well off (27 Dec 2026: "near the middle" with Jupiter 60' out).
  const float off = hypotf(mcView.cx - mcSubW / 2.0f, mcView.cy - mcSubH / 2.0f);
  if (findBody != SkyBody::SUN && !mc.told && !mc.centred && (!mc.tries || off > 0.1f * min(mcSubW, mcSubH))) {
    if (mc.tries) mcSay("The Sun is in your main camera's picture, but not in the middle.");
    mc.ox = mc.oy = 0; centredCount = 0; mc.warn = true;
    logMsg("Main camera check: %s Target not changed.", mc.msg);
    mcReadClose();
    return;
  }
  cfg.targetX = mcTargetX(); cfg.targetY = mcTargetY();
  saveSettings();
  logMsg("Main camera check: %s Target saved (%.1f, %.1f).", mc.msg, cfg.targetX, cfg.targetY);
  mcReadClose();
}

static void mcFail(const char* why) {
  mc.st = McSt::FAIL;
  mc.ox = mc.oy = 0;
  centredCount = 0;
  mcSay("%s", why);
  logMsg("Main camera check: %s", why);
  mcReadClose();
}

// ---------------- The check after every Find (owner, 22 Dec 2026) ----------------
// The main camera is what matters: the finder's bracket gives a little (5' in an hour that day), so each Find, and each
// calibration after a meridian flip, ends by centring the Sun in the main camera and saving the target again. Only when
// the finder can take the Previews itself (the user's ASIAIR key; it takes none unless the app is on Preview and idle),
// and not over a framing the user saved on purpose. If anything's in the way it keeps the saved target and says so.
static bool mcAutoOn = true, mcFramed = false;
void loadMcAuto() { prefs.begin("solarfinder", true); mcAutoOn = prefs.getBool("mcauto", true); mcFramed = prefs.getBool("framed", false); prefs.end(); }
void setMcAuto(bool on) {
  mcAutoOn = on;
  prefs.begin("solarfinder", false); prefs.putBool("mcauto", on); prefs.end();
  logMsg("Main camera check after each Find: %s.", on ? "on" : "off");
}
static void mcSetFramed(bool f) {
  if (f == mcFramed) return;
  mcFramed = f;
  prefs.begin("solarfinder", false); prefs.putBool("framed", f); prefs.end();
}
static bool mcAutoCan() { return airMode() && !visualUse && airKeySet() && thumbsAvailable(); }

// The check after Find can't go on: hold the best target known.
static McRun mcBefore;           // what the page showed before a look again
static uint32_t mcLookedAt = 0;  // the last check's end, or a Find's hold
static bool mcFirstAgain = true;
static bool mcCloseUp = false;   // the last look again saw only part of the Sun: no more of them until the next Find
static void mcQuietEnd(const char* why) {
  shootStop();
  if (findBody != SkyBody::SUN && !targetSet() && !mc.phase && mode == Mode::CENTRING) {  // first-time setup: the user can still say
    mcSay("%s", why);  // names the Moon or planet
    logMsg("Main camera: the finder couldn't check it itself (%s) Asking on the page.", mc.msg);
    mcNightAsk();
    return;
  }
  if (mc.again && !mc.phase) {
    mc = mcBefore;
    mc.ox = mc.oy = 0;
    mcReadClose();
    logMsg("Main camera: not checked again this time (%s) Holding the saved target.", why);
    return;
  }
  if (mc.phase) { mc.ox = mc.phase >= 3 ? mc.sox : mc.bx; mc.oy = mc.phase >= 3 ? mc.soy : mc.by; mcSucceed("The Sun is in your main camera's picture, not centred yet."); }
  else { mc.st = McSt::DONE; mc.ox = mc.oy = 0; centredCount = 0; mcReadClose(); }
  mc.warn = true;
  mcSay("Main camera not checked: %s", why);
  logMsg("Main camera check after Find stopped: %s%s", mc.msg + strlen("Main camera not checked: "), findBody == SkyBody::SUN ? " Holding the saved target." : "");
}

// A Moon or planet run: the main camera check is the Sun's, so nothing of it carries on.
void mcNightRun() {
  if (mc.bg) mcReadClose();
  mc = McRun();
}

// ---------------- The same check for the Moon and planets (owner, 26 Dec 2026) ----------------
// After each Find, once centred in the finder: a Preview by the finder itself, and the target moved until it's in the main
// camera's middle. Only with the ASIAIR key, and never a search: if it isn't in the picture, the finder keeps to its target.
// The Sun, Moon and planets share one target: seen on the sky, they land within 2' of each other in the main camera.
static bool mcNightWant() { return findBody != SkyBody::SUN && mcAutoOn && mcAutoCan() && !mcFramed; }
// A planet is let go once centred: not while the check is still to come, or running.
bool mcNightPending() {
  return isPlanet(findBody) && ((mc.st == McSt::OFF && mc.autoArmed && (mcNightWant() || !targetSet())) || mc.st == McSt::HOLD ||
                                mc.st == McSt::SUB || (mc.st == McSt::FRAME && mc.hand));
}
// Said when a planet's run ends: whether the main camera saw it centred.
const char* mcNightResult() { return mc.st == McSt::DONE || mc.st == McSt::FAIL ? mc.msg : ""; }
bool mcNightCentred() { return mc.st == McSt::DONE && mc.centred; }

void mcStart() {
  if (mode == Mode::ERROR) return;
  mc = McRun();
  mc.t0x = targetX(); mc.t0y = targetY();
  mc.autoSrc = (MC_READ_SUBS || thumbsAvailable()) && airMode() && !visualUse;
  thumbNight(findBody != SkyBody::SUN, isPlanet(findBody));
  mc.st = McSt::HOLD;
  mcDarkRef = 0;
  if (mode == Mode::IDLE) startFinder();
  mcSay("Waiting for the finder to hold the Sun.");
  logMsg("Main camera check started (%s).", mc.autoSrc ? "asking on the page, and looking at the ASIAIR's saved subs" : "asking on the page");
}

// First-time setup on the Moon or a planet (owner, 27 Dec 2026: it needn't be the Sun), when the finder can't take the
// Previews itself: the same questions as on the Sun, answered on the page. A planet is kept centred meanwhile.
constexpr uint32_t MC_NIGHT_ASK_MS = 10 * 60000UL;  // a planet: let go if nobody answers
void mcNightAsk() {
  mcReadClose();
  mcStart();
  mc.autoSrc = false;
  mc.told = true;
}
bool mcByHand() { return mc.hand && mc.st == McSt::FRAME; }

void mcCancel() {
  if (mc.st == McSt::OFF) return;
  const bool wasFraming = mc.st == McSt::FRAME;
  mc.st = McSt::OFF;
  mc.ox = mc.oy = 0;
  centredCount = 0;
  mcReadClose();
  logMsg(wasFraming ? "Framing undone." : "Main camera check cancelled.");
}

// The next point of a square spiral round the start: ring n has 8n points.
static bool mcSpiral(int k, float* x, float* y) {
  const float across = isPlanet(findBody) ? cfg.focalMm * SUN_DIAMETER_RAD / (sensorWidthMm / frameW) : expectedDiamPx();  // a planet is a point: the Sun's steps
  const float step = 1.4f * across / 2;  // grid spacing under the disc's diameter: it can't slip between
  int n = 1;
  while ((2 * n + 1) * (2 * n + 1) - 1 < k) n++;
  if (n * step * arcsecPerPx() / 60 > MC_SEARCH_ARCMIN + 0.5f * step * arcsecPerPx() / 60) return false;
  const int m = k - 1 - ((2 * n - 1) * (2 * n - 1) - 1), side = m / (2 * n), p = m % (2 * n);
  int i, j;
  if (side == 0) { i = n; j = -n + 1 + p; }
  else if (side == 1) { i = n - 1 - p; j = n; }
  else if (side == 2) { i = -n; j = n - 1 - p; }
  else { i = -n + 1 + p; j = -n; }
  *x = i * step; *y = j * step;
  return true;
}

static void mcSearchNext() {
  float x, y;
  if (!mcSpiral(++mc.spiral, &x, &y)) {
    mcFail(visualUse ? "No Sun in the eyepiece within 1 deg of where the finder points. Check that the finder's bracket "
                       "points the same way as the scope, then Check again."
                     : "No Sun in the main camera within 1 deg of where the finder points. Check that the finder's bracket "
                       "points the same way as the scope, then Check again.");
    return;
  }
  mcSay(visualUse ? "No Sun in the eyepiece yet: searching round (step %d)." : "No Sun in the main camera yet: searching round (step %d).", mc.spiral);
  logMsg("Main camera: no Sun. Search step %d: target moved %.1f, %.1f px.", mc.spiral, x, y);
  mcSetOffset(x, y);
}

// Moves the target so the Sun shifts (ex, ey) px in the sub, from the offset (fx, fy), through the learned map.
static void mcMoveBy(float fx, float fy, float ex, float ey) {
  const float det = mc.m[0] * mc.m[3] - mc.m[1] * mc.m[2];
  float dx = (mc.m[3] * ex - mc.m[1] * ey) / det, dy = (-mc.m[2] * ex + mc.m[0] * ey) / det;
  const float lim = findBody == SkyBody::SUN ? 40 : 120, len = hypotf(dx, dy);  // at night the way there is clear of twigs and cloud edges
  if (len > lim) { dx *= lim / len; dy *= lim / len; }
  mcSay("Centring the Sun in your main camera (move %d).", mc.tries);
  logMsg("Main camera: centring move %d, target moved %.2f, %.2f px.", mc.tries, dx, dy);
  mcSetOffset(fx + dx, fy + dy);
}

static bool mcCropped() { return mcSubW * mcSubH < mcFullW * mcFullH; }
// How far (sub px) from the middle still counts as centred.
static float mcTol(const MainView& v) {
  const float side = min(mcSubW, mcSubH);
  if (isPlanet(findBody)) return (mc.quiet && mc.phase == 0 ? 0.03f : 0.012f) * side;  // a spot: its size says nothing
  return constrain((mc.quiet && mc.phase == 0 ? MC_CENTRE_SUN_NEAR : mc.canShoot || mc.cont ? MC_CENTRE_SUN : MC_CENTRE_SUN_ASK) * v.r, 0.006f * side, MC_CENTRE_TOL * side);
}
static bool mcHasCentre(const MainView& v) { return v.kind == MainKind::DISC || (v.kind == MainKind::PARTIAL && v.r > 0); }

// The map from finder moves to Sun shifts in the sub, from every sub with a centre so far. With moves in
// one direction only, the main camera is taken as not mirrored against the finder (no diagonal); a move
// in another direction settles it. Returns false if there's nothing usable.
static bool mcFitM(bool* both) {
  float dxx = 0, dxy = 0, dyy = 0, sxx = 0, sxy = 0, syx = 0, syy = 0;
  for (int i = 1; i < mc.nObs; i++) {
    const float dx = mc.ofx[i] - mc.ofx[0], dy = mc.ofy[i] - mc.ofy[0];
    const float ex = mc.scx[i] - mc.scx[0], ey = mc.scy[i] - mc.scy[0];
    dxx += dx * dx; dxy += dx * dy; dyy += dy * dy;
    sxx += ex * dx; sxy += ex * dy; syx += ey * dx; syy += ey * dy;
  }
  const float tr = dxx + dyy, det = dxx * dyy - dxy * dxy;
  *both = false;
  if (tr < 1e-4f) return false;
  if (det > 0.05f * tr * tr) {
    mc.m[0] = (sxx * dyy - sxy * dxy) / det; mc.m[1] = (sxy * dxx - sxx * dxy) / det;
    mc.m[2] = (syx * dyy - syy * dxy) / det; mc.m[3] = (syy * dxx - syx * dxy) / det;
    *both = true;
  } else {
    const float a = (sxx + syy) / tr, b = (syx - sxy) / tr;
    mc.m[0] = a; mc.m[1] = -b; mc.m[2] = b; mc.m[3] = a;
  }
  return fabsf(mc.m[0] * mc.m[3] - mc.m[1] * mc.m[2]) > 1e-4f;
}


// How badly one turned (and, with flip, mirrored) picture at one scale fits every reading so far: the worst miss, sub px.
static float mcOneMapMiss(bool flip) {
  const int n = mc.nObs;
  float mx = 0, my = 0, cx = 0, cy = 0;
  for (int i = 0; i < n; i++) { mx += mc.ofx[i] / n; my += mc.ofy[i] / n; cx += mc.scx[i] / n; cy += mc.scy[i] / n; }
  const float f = flip ? -1 : 1;
  float a = 0, b = 0, d = 0;
  for (int i = 0; i < n; i++) {
    const float x = mc.ofx[i] - mx, y = f * (mc.ofy[i] - my), u = mc.scx[i] - cx, v = mc.scy[i] - cy;
    a += u * x + v * y; b += v * x - u * y; d += x * x + y * y;
  }
  if (d < 1e-4f) return 0;
  a /= d; b /= d;
  float worst = 0;
  for (int i = 0; i < n; i++) {
    const float x = mc.ofx[i] - mx, y = f * (mc.ofy[i] - my);
    worst = max(worst, hypotf(mc.scx[i] - cx - (a * x - b * y), mc.scy[i] - cy - (b * x + a * y)));
  }
  return worst;
}
// A planet's readings must all fit one such picture. If not, one was of something else: the oldest go, and centring
// carries on from the rest (a wrong first reading sent it the wrong way to the end: 27 Dec 2026).
static void mcHeal() {
  if (!isPlanet(findBody)) return;
  bool dropped = false;
  while (mc.nObs >= 3 && min(mcOneMapMiss(false), mcOneMapMiss(true)) > 3) {
    for (int i = 1; i < mc.nObs; i++) { mc.ofx[i - 1] = mc.ofx[i]; mc.ofy[i - 1] = mc.ofy[i]; mc.scx[i - 1] = mc.scx[i]; mc.scy[i - 1] = mc.scy[i]; }
    mc.nObs--; dropped = true;
  }
  if (dropped && mc.healed < 3) { mc.healed++; mc.tries = max(0, mc.tries - 1); logMsg("Main camera: an earlier reading doesn't fit the others: left out."); }
}

// A sub showed the Sun off the middle: save where it is, and offer to centre it (the user chooses).
static void mcOffer(const MainView& v) {
  const float d = hypotf(v.cx - mcSubW / 2.0f, v.cy - mcSubH / 2.0f) / (min(mcSubW, mcSubH) / 2.0f);
  mcSucceed("The Sun is in your main camera's picture.");
  mc.bg = false;
  mc.offer = true; mc.offR = v.r;
  mcSay("Your saved sub shows the Sun %d%% of the way from the middle to the edge. Centre it? The finder makes a small "
        "test move, then asks for one or two more Previews (press Save each time).", (int)lroundf(min(1.0f, d) * 100));
}

// The page's Centre it: test move, then centring moves, each checked with the next sub.
void mcCentre() {
  if (mc.st != McSt::DONE || !mc.offer || !mc.autoSrc || mode != Mode::CENTRING) return;
  mc.offer = false;
  const float shortSide = min(mcSubW, mcSubH);
  const float scale = mc.offR / max(1.0f, expectedDiamPx() / 2);  // main px per finder px
  mc.step = constrain(0.15f * shortSide / max(0.1f, scale), 0.6f, 8.0f);
  mc.phase = 1;
  mc.bx = mc.ox; mc.by = mc.oy;
  logMsg("Main camera: centring asked for. Test move %.1f px.", mc.step);
  mcSetOffset(mc.ox + mc.step, mc.oy);
}

void mcNoThanks() {
  if (!mc.offer) return;
  mc.offer = false;
  mcSay("Saved where it is.");
}

// After the user's Yes: a sub read in the background. A centre in it: centred, or offer to centre it.
static void mcAfterYes() {
  const MainView& v = mcView;
  if (v.kind == MainKind::DARK || v.kind == MainKind::NONE) {
    logMsg("Main camera sub: no Sun (taken before it got there?). Still reading.");
    return;
  }
  mc.bg = false;
  if (mcCropped() || !mcHasCentre(v)) { mcSay("Saved. Your sub shows the Sun too."); return; }
  if (mc.nObs < MC_MAX_OBS) {
    mc.ofx[mc.nObs] = mc.ox; mc.ofy[mc.nObs] = mc.oy; mc.scx[mc.nObs] = v.cx; mc.scy[mc.nObs] = v.cy; mc.nObs++;
  }
  if (hypotf(mcSubW / 2.0f - v.cx, mcSubH / 2.0f - v.cy) < mcTol(v)) {
    mcSay("Saved. Your sub shows the Sun centred in your main camera.");
    logMsg("Main camera sub: Sun centred.");
    return;
  }
  mcOffer(v);
}

// ---------------- Close-up cameras: the Sun's centre from its edge ----------------
// The picture can't show the whole disc, so from a place on the Sun the finder moves out three ways (120 deg apart)
// until each shows the edge. The Sun's size is known, so three places on its edge give its centre.
constexpr int MC_EDGE_STEPS = 24;       // subs in all before giving up
static float mcSunR() { return expectedDiamPx() / 2; }  // finder px
// The disc is wider than the picture's longer side: with it centred no edge would show. (Wider than the shorter side
// only, both its sides show, and the usual centring works.)
static bool mcTooClose(const MainView& v) {
  return v.kind == MainKind::FILLED || (v.kind == MainKind::PARTIAL && (v.r <= 0 || 2 * v.r > 0.92f * max(mcSubW, mcSubH)));
}

// Fits the offset of the Sun's centre (c), the main camera's scale (k, sub px per finder px) and its turn and mirror
// to the edges seen: |o - c| = R - in / k, and the way to the centre in the sub is that of (o - c), turned.
// Returns how badly they disagree (about 1: as well as they can be measured), or -1.
static float mcEdgeFit(float* cx, float* cy) {
  const int n = mc.nEdge;
  const float R = mcSunR();
  if (n < 2) return -1;
  float lr = 0; int nr = 0;
  for (int i = 0; i < n; i++) if (mc.er[i] > 0) { lr += logf(mc.er[i] / R); nr++; }
  const float k0 = nr ? expf(lr / nr) : 0, kMin = 0.4f * min(mcSubW, mcSubH) / R;
  float best = 1e9f, bk = 0, ba = 0, bs = 1;
  for (int q = 0; q < 70; q++) {
    const float k = kMin * powf(1.06f, q);
    for (int st = 0; st < 2; st++) {
      // Two starts: the running guess, and the middle of the edges.
      float x = mc.ecx, y = mc.ecy;
      if (st) { x = y = 0; for (int i = 0; i < n; i++) { x += mc.eox[i] / n; y += mc.eoy[i] / n; } }
      for (int it = 0; it < 12; it++) {
        float a = 1e-4f, b = 0, c = 1e-4f, gx = 0, gy = 0;
        for (int i = 0; i < n; i++) {
          const float dx = x - mc.eox[i], dy = y - mc.eoy[i], d = max(1e-3f, hypotf(dx, dy)), e = d - (R - mc.ein[i] / k);
          const float ux = dx / d, uy = dy / d;
          a += ux * ux; b += ux * uy; c += uy * uy; gx += ux * e; gy += uy * e;
        }
        const float det = a * c - b * b;
        if (fabsf(det) < 1e-6f) break;
        x -= (c * gx - b * gy) / det; y -= (a * gy - b * gx) / det;
      }
      float cost = 0;
      for (int i = 0; i < n; i++) { const float e = (hypotf(x - mc.eox[i], y - mc.eoy[i]) - (R - mc.ein[i] / k)) / (0.03f * R); cost += e * e; }
      if (k0 > 0) { const float e = logf(k / k0) / 0.2f; cost += e * e; }
      for (int f = 1; f >= -1; f -= 2) {
        // The turn that best takes (o - c), mirrored or not, to the way seen in the sub.
        float sc = 0, ss = 0;
        for (int i = 0; i < n; i++) {
          const float dx = mc.eox[i] - x, dy = (mc.eoy[i] - y) * f, d = max(1e-3f, hypotf(dx, dy));
          sc += (dx * mc.enx[i] + dy * mc.eny[i]) / d; ss += (dx * mc.eny[i] - dy * mc.enx[i]) / d;
        }
        const float off = 2 * (n - hypotf(sc, ss)) / (0.1f * 0.1f);  // sum of squared angles, 0.1 rad each
        if (cost + off < best) { best = cost + off; *cx = x; *cy = y; bk = k; ba = atan2f(ss, sc); bs = f; }
      }
    }
  }
  if (best > 1e8f) return -1;
  mc.m[0] = bk * cosf(ba); mc.m[1] = -bk * sinf(ba) * bs; mc.m[2] = bk * sinf(ba); mc.m[3] = bk * cosf(ba) * bs;
  return sqrtf(best / (2 * n));
}

static void mcRayDir(int k, float* x, float* y) { const float a = 2.0943951f * k; *x = cosf(a); *y = sinf(a); }

static void mcRayGo(float t) {
  float ux, uy; mcRayDir(mc.ray, &ux, &uy);
  mc.rAt = t;
  mcSay("Your camera sees only part of the Sun: finding its edge to work out the centre (side %d of 3).", mc.ray + 1);
  logMsg("Main camera: close-up, looking for the Sun's edge, side %d of 3, %.1f px out.", mc.ray + 1, t);
  mcSetOffset(mc.ebx + ux * t, mc.eby + uy * t);
}

// Out along the next side, to where the edge should be going by the centre guessed so far.
static void mcRayStart(int k) {
  mc.ray = k; mc.rIn = 0; mc.rOut = 0;
  float ux, uy; mcRayDir(k, &ux, &uy);
  const float R = mcSunR(), wx = mc.ebx - mc.ecx, wy = mc.eby - mc.ecy, b = wx * ux + wy * uy, q = b * b - (wx * wx + wy * wy - R * R);
  mcRayGo(q > 0 ? constrain(-b + sqrtf(q), 0.15f * R, 2 * R) : R);
}

static void mcEdgeGiveUp(const char* why) {
  logMsg("Main camera: the Sun's edge search stopped (%s).", why);
  mc.ox = mc.sox; mc.oy = mc.soy;
  centredCount = 0;  // back to where it was first seen
  mc.phase = 0;
  mcSucceed("The Sun is in your main camera's picture (a close-up). To move to another part of it, press Move the Sun in the picture.");
}

// One sub of the edge search.
static void mcEdgeStep(const MainView& v) {
  const float R = mcSunR();
  const bool in = v.kind == MainKind::FILLED || (v.edge && v.in > 0);
  if (mc.phase == 4) {  // at the centre worked out: the Sun must fill the middle
    if (!in) { mcEdgeGiveUp("no Sun at the centre it worked out"); return; }
    mc.mOk = true;
    mcSucceed("The middle of the Sun is in the middle of your main camera's picture (a close-up). To move to a sunspot or the edge, press Move the Sun in the picture.");
    return;
  }
  if (mc.phase != 3) {
    mc.phase = 3; mc.nEdge = 0; mc.eSteps = 0; mc.nObs = 0; mc.ray = -1; mc.rAt = 0;
    mc.sox = mc.ox; mc.soy = mc.oy; mc.ecx = mc.ox; mc.ecy = mc.oy;
    cfg.targetX = mcTargetX(); cfg.targetY = mcTargetY();
    saveSettings();
    logMsg("Main camera: a close-up, only part of the Sun fits. Target saved (%.1f, %.1f); finding the Sun's centre from its edge.", cfg.targetX, cfg.targetY);
  }
  if (++mc.eSteps > MC_EDGE_STEPS) { mcEdgeGiveUp("too many steps"); return; }
  if (mc.ray < 0) {
    if (in) { mc.ebx = mc.ox; mc.eby = mc.oy; mcRayStart(0); return; }
    // First seen from off the Sun: step 120 deg apart, and on from any place that's nearer to it.
    if (!v.edge && mc.rAt == 0) { mcEdgeGiveUp("no way onto the Sun"); return; }
    const float here = v.edge ? v.in : -1e9f;
    if (mc.rAt == 0) { mc.rIn = here; mc.ebx = mc.ox; mc.eby = mc.oy; mc.rOut = 0; }
    else if (here > mc.rIn) { mc.rIn = here; mc.ebx = mc.ox; mc.eby = mc.oy; mc.rAt = 0; }  // nearer: the same way again
    else { mc.rOut += 1; }
    if (mc.rAt >= 3) { mcEdgeGiveUp("no way onto the Sun"); return; }
    mc.rAt += 1;
    const float a = 2.0943951f * mc.rOut;
    mcSay("Your camera sees only the Sun's edge: moving onto the Sun.");
    logMsg("Main camera: only the Sun's edge in view, moving onto it (step %d).", mc.eSteps);
    mcSetOffset(mc.ebx + 0.5f * R * cosf(a), mc.eby + 0.5f * R * sinf(a));
    return;
  }
  // Where the edge crosses the middle: known if it's in view, else between the furthest place on and the nearest off.
  const bool seen = v.edge && v.kind == MainKind::PARTIAL;
  if (!seen) {
    if (in) mc.rIn = mc.rAt; else mc.rOut = mc.rAt;
    if (mc.rOut > 0 && mc.rOut - mc.rIn < 0.04f * R) { mcEdgeGiveUp("no clear edge between the Sun and the sky"); return; }
    if (!mc.rOut && mc.rIn > 2.3f * R) { mcEdgeGiveUp("no edge where it should be"); return; }
    mcRayGo(mc.rOut > 0 ? 0.5f * (mc.rIn + mc.rOut) : mc.rIn + 0.45f * R);
    return;
  }
  const int i = mc.nEdge++;
  mc.eox[i] = mc.ox; mc.eoy[i] = mc.oy; mc.enx[i] = v.nx; mc.eny[i] = v.ny; mc.ein[i] = v.in; mc.er[i] = v.r;
  logMsg("Main camera: the Sun's edge, side %d of 3, %.0f px from the middle of the sub.", mc.ray + 1, v.in);
  if (i == 0) {
    float ux, uy; mcRayDir(0, &ux, &uy);
    mc.ecx = mc.ox - R * ux; mc.ecy = mc.oy - R * uy;  // a first guess: straight out from the centre
  } else {
    float x = mc.ecx, y = mc.ecy;
    const float bad = mcEdgeFit(&x, &y);
    if (bad >= 0 && hypotf(x - mc.ebx, y - mc.eby) < 1.1f * R) { mc.ecx = x; mc.ecy = y; }
    if (mc.nEdge == 3) {
      logMsg("Main camera: the Sun's centre is %.1f, %.1f px from the start (fit %.1f).", mc.ecx - mc.sox, mc.ecy - mc.soy, bad);
      if (bad < 0 || bad > 3) { mcEdgeGiveUp("the three edges don't fit one Sun"); return; }
      mc.phase = 4;
      mcSay("Moving to the middle of the Sun.");
      mcSetOffset(mc.ecx, mc.ecy);
      return;
    }
  }
  mcRayStart(mc.ray + 1);
}

// What the main camera saw at the current offset (from a sub, or the user's answer: sun true/false).
static void mcJudge(bool sun, bool fromSub) {
  const MainView& v = mcView;
  const float cw = mcSubW / 2.0f, ch = mcSubH / 2.0f, shortSide = min(mcSubW, mcSubH);
  if (fromSub && mc.phase >= 3) { mcEdgeStep(v); return; }
  if (!sun) {
    if (mc.phase == 0 && fromSub) {
      // Full auto (ASIAIR, 9 Dec 2026, owner): a sub saved since the finder held here shows no Sun: search.
      logMsg("Main camera: your saved sub shows no clear Sun: searching round.");
      mcSearchNext();
      return;
    }
    if (mc.phase == 0) { mcSearchNext(); return; }
    // Lost it in a test or centring move: go back to where it was last seen, and stop there.
    mc.ox = mc.bx; mc.oy = mc.by;
    mcSucceed("The Sun is in your main camera's picture.");
    return;
  }
  const bool cropped = mc.autoSrc && mcCropped();
  // A look again through a close-up camera: finding its centre means moving out to the Sun's edge and back, never in the
  // middle of a hold. The Sun is in the picture: leave it.
  if (mc.again && mc.phase == 0 && !cropped && mcTooClose(v)) { mcCloseUp = true; mcQuietEnd("your camera sees only part of the Sun."); return; }
  // A close-up: only with real pixel values, and when the user needn't take each Preview.
  if (fromSub && mc.autoSrc && mc.phase == 0 && !cropped && mcRaw && (mc.canShoot || mc.cont) && mcTooClose(v)) { mcEdgeStep(v); return; }
  if (!mc.autoSrc || cropped || !mcHasCentre(v)) {
    if (mc.phase) { mc.ox = mc.bx; mc.oy = mc.by; }
    mcSucceed(cropped ? "The Sun is in your main camera's picture. That sub was cropped (Focus or Video mode): "
                        "for centring, Check again with a full-frame Preview sub."
              : v.kind == MainKind::FILLED ? "The Sun fills your main camera's picture."
                                           : "The Sun is in your main camera's picture.");
    return;
  }
  mc.bx = mc.ox; mc.by = mc.oy;
  if (mc.nObs < MC_MAX_OBS) {
    mc.ofx[mc.nObs] = mc.ox; mc.ofy[mc.nObs] = mc.oy; mc.scx[mc.nObs] = v.cx; mc.scy[mc.nObs] = v.cy; mc.nObs++;
  }
  mcHeal();
  bool both = false;
  const bool mapped = mc.nObs >= 2 && mcFitM(&both);
  if (both) mc.mOk = true;
  if (hypotf(cw - v.cx, ch - v.cy) < mcTol(v)) {
    if (mapped) {  // the map just put it in the middle
      mc.mOk = true;
      if (mc.autoSrc && !mcCropped()) setMainField(shortSide / sqrtf(fabsf(mc.m[0] * mc.m[3] - mc.m[1] * mc.m[2])) * arcsecPerPx() / 60);
    }
    mc.centred = true;
    mcSetFramed(false);
    mcSucceed("The Sun is centred in your main camera.");
    return;
  }
  if (mc.phase == 0 && findBody != SkyBody::SUN) logMsg("Main camera: %s is in the picture, off the middle: centring.", bodyThe());
  else if (mc.phase == 0) {
    // Full auto: keep this place now (in case centring is stopped), then centre it.
    cfg.targetX = mcTargetX(); cfg.targetY = mcTargetY();
    saveSettings();
    logMsg("Main camera: Sun in the saved sub, off the middle. Target saved (%.1f, %.1f); centring it.", cfg.targetX, cfg.targetY);
  }
  if (mc.nObs == 1 && mc.again && mc.mOk) {  // the last check learned how the camera is turned: no test move
    mc.tries++; mc.phase = 2;
    mcMoveBy(mc.ox, mc.oy, cw - v.cx, ch - v.cy);
    return;
  }
  if (mc.nObs == 1) {
    // Test move: big enough to measure, small enough to keep the Sun in the sub.
    const float scale = v.r / max(1.0f, expectedDiamPx() / 2);  // main px per finder px
    mc.step = isPlanet(findBody) ? 8.0f : constrain(0.15f * shortSide / max(0.1f, scale), 0.6f, 8.0f);
    mc.phase = 1;
    logMsg("Main camera: %s at %.0f, %.0f in the sub. Test move %.1f px.", bodyUc(), v.cx, v.cy, mc.step);
    mcSetOffset(mc.ox + mc.step, mc.oy);
    return;
  }
  if (!mapped) { mcSucceed("The Sun is in your main camera's picture."); return; }
  if (mc.tries >= MC_CENTRE_TRIES) { mcSucceed("The Sun is in your main camera's picture, near the middle."); return; }
  mc.tries++; mc.phase = 2;
  mcMoveBy(mc.ox, mc.oy, cw - v.cx, ch - v.cy);
}

// A new sub has been read. Subs arriving while the mount moves, or two in one wait, mean the ASIAIR is
// taking them on its own: then nobody needs asking (cropped ones still can't be used to aim).
static void mcOnSub() {
  const uint32_t now = millis();
  if (mc.st == McSt::HOLD) mc.cont = true;
  if (mc.st == McSt::SUB || (mc.st == McSt::DONE && mc.bg)) {
    if (mc.ownShot) { mc.newSub = true; mc.ownShot = false; return; }  // the finder's own Preview: taken here, not a stream
    if (mc.subsThisWait && now - mc.lastSubAt < MC_CONT_MS) mc.cont = true;
    mc.subsThisWait++;
    // Only a sub asked for once the finder held here (a download started before a move is from the old place);
    // with subs streaming, one asked for well after the move.
    if ((int32_t)(rd.askMs - mc.holdAt) >= (mc.cont ? 4000 : 0)) mc.newSub = true;
  }
  mc.lastSubAt = now;
}

void mcAnswer(bool sun) {
  if (mc.st != McSt::SUB || !mc.asked) return;
  mc.asked = false;
  logMsg("%s: %s (from the page).", visualUse ? "Eyepiece" : "Main camera", sun ? "Sun in view" : "no Sun in view");
  if (sun && visualUse) {
    // Visual: save where it is now, then the user centres it by eye with the arrows and presses Done.
    mcSucceed("The Sun is in the eyepiece.");
    const float tx = cfg.targetX, ty = cfg.targetY;
    const bool told = mc.told;
    mc = McRun();
    mc.t0x = tx; mc.t0y = ty; mc.hand = true; mc.told = told;
    mc.st = McSt::FRAME;
    mcSay("The Sun is in the eyepiece. Centre it with the arrows (they move the scope N, S, E, W), then press Done.");
    return;
  }
  if (mc.autoSrc && sun && findBody == SkyBody::SUN) {
    // Saved now; the sub being read (or the next) is checked in the background, to offer centring.
    cfg.targetX = mcTargetX(); cfg.targetY = mcTargetY();
    saveSettings();
    mc.st = McSt::DONE; mc.bg = true; mc.bgSince = millis(); mc.newSub = false;
    mc.ownShot = false;
    mc.shoot = shootStart();
    mcSay(mc.shoot ? "Saved. Taking a Preview to check the centring." : "Saved. To have the finder check the centring, take a Preview in the ASIAIR app and press Save.");
    logMsg("Main camera check: Sun in view (from the page). Target saved (%.1f, %.1f); reading subs to check the centring.", cfg.targetX, cfg.targetY);
    return;
  }
  if (mc.autoSrc) mcReadClose();  // a sub from here is no use now: the finder moves on
  mcJudge(sun, false);
}

// Framing: moves the target a little. dir 0..3: up, down, left, right in the main camera's picture when
// the check learned how it's turned; else north, south, east, west on the sky.
void mcFrame(int dir, float arcmin) {
  if (!targetSet()) { logMsg("Framing: finish the first-time setup first."); return; }
  if (mode == Mode::IDLE) { logMsg("Framing: press Find the Sun first, so the mount can follow."); return; }
  if (mc.st != McSt::FRAME) {
    const bool learned = mc.mOk;
    float m[4]; memcpy(m, mc.m, sizeof(m));
    mc = McRun();
    mc.hand = false;
    mc.mOk = learned; memcpy(mc.m, m, sizeof(m));
    mc.t0x = cfg.targetX; mc.t0y = cfg.targetY;
  }
  mc.st = McSt::FRAME;
  const float px = arcmin * 60 / arcsecPerPx();
  float dx = 0, dy = 0;
  if (mc.mOk && !visualUse) {
    static const float pv[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};  // how the Sun should move in the sub
    const float det = mc.m[0] * mc.m[3] - mc.m[1] * mc.m[2];
    // Moving the target moves the Sun in the sub by M * d; to frame further "up" the Sun moves down.
    const float ex = -pv[dir][0], ey = -pv[dir][1];
    dx = (mc.m[3] * ex - mc.m[1] * ey) / det; dy = (-mc.m[2] * ex + mc.m[0] * ey) / det;
  } else {
    // Pointing north = the Sun held further along DEC+'s picture direction; west = along RA+'s.
    // PC mode: from the test slews' north and east (on an alt-az mount holding with MoveAxis, RA+ and DEC+ are
    // azimuth and altitude moves).
    const bool sky = (cal.nX != 0 || cal.nY != 0) && (cal.eX != 0 || cal.eY != 0);
    const float rX = sky ? -cal.eX : cal.raX, rY = sky ? -cal.eY : cal.raY, dX = sky ? cal.nX : cal.decX, dY = sky ? cal.nY : cal.decY;
    const float rl = max(1e-6f, hypotf(rX, rY)), dl = max(1e-6f, hypotf(dX, dY));
    const float nx = dX / dl, ny = dY / dl, wx = rX / rl, wy = rY / rl;
    if (dir == 0) { dx = nx; dy = ny; } else if (dir == 1) { dx = -nx; dy = -ny; }
    else if (dir == 2) { dx = -wx; dy = -wy; } else { dx = wx; dy = wy; }
  }
  const float l = max(1e-6f, hypotf(dx, dy));
  mc.ox += dx / l * px; mc.oy += dy / l * px;
  const float m = expectedDiamPx() + 2;
  mc.ox = constrain(mc.t0x + mc.ox, m, frameW - 1 - m) - mc.t0x;
  mc.oy = constrain(mc.t0y + mc.oy, m, frameH - 1 - m) - mc.t0y;
  centredCount = 0;
  if (mc.hand) mcSay("Moved %.1f'. Centred in the eyepiece? Press Done.", hypotf(mc.ox, mc.oy) * arcsecPerPx() / 60);
  else mcSay(visualUse ? "Framing moved %.1f' from the saved target. Look in the eyepiece, then press Keep it here."
                       : "Framing moved %.1f' from the saved target. Take a Preview to check, then press Keep it here.", hypotf(mc.ox, mc.oy) * arcsecPerPx() / 60);
}

void mcFrameSave() {
  if (mc.st != McSt::FRAME) return;
  cfg.targetX = mcTargetX(); cfg.targetY = mcTargetY();
  saveSettings();
  mcSetFramed(!mc.hand);
  mc.st = McSt::DONE;
  mc.ox = mc.oy = 0; mc.t0x = cfg.targetX; mc.t0y = cfg.targetY;
  mcSay(mc.hand ? "Centred and saved: Find the Sun goes straight back to it." : "Framing saved: Find the Sun goes straight back to it.");
  if (mc.hand) mc.centred = true;
  mc.hand = false;
  logMsg("Framing saved: target (%.1f, %.1f).", cfg.targetX, cfg.targetY);
}

static void mcPrompt() {
  if (mc.shoot) {
    if (mc.phase == 1) mcSay("The finder moved the scope a little to learn how your camera is turned. Taking a Preview.");
    else if (mc.phase == 2) mcSay("The finder moved the Sun towards the middle (move %d). Taking a Preview.", mc.tries);
    else if (mc.phase >= 3) {}  // the edge search says where it is
    else mcSay(mc.spiral ? "The finder moved the scope (search step %d). Taking a Preview." : "Taking a Preview with your main camera.", mc.spiral);
    return;
  }
  if (mc.phase >= 3) {}  // the edge search says where it is
  else if (mc.cont) mcSay(mc.phase == 0 ? "Looking at your saved subs." : "Waiting for the next saved sub.");
  else if (mc.phase == 1) mcSay("Take a Preview in the ASIAIR app and press Save. The finder moved the scope a little to learn how your camera is turned.");
  else if (mc.phase == 2) mcSay("Take a Preview and press Save: the finder moved the Sun towards the middle (move %d).", mc.tries);
  else if (!mc.spiral) mcSay("%s", "");  // the page shows the steps and what the finder is doing
  else mcSay("%s", "");  // the page shows the steps and what the finder is doing  // the page shows the step
}

// A Preview of the Moon that couldn't be measured: true if it was dealt with here. The Moon's place in the thumbnail is some
// cells out, and mixed with a measured one it sends the scope the wrong way (27 Dec 2026: 44' off). Take another instead.
static bool mcBadRead() {
  if (findBody != SkyBody::MOON || !mc.quiet || mc.st != McSt::SUB) return false;
  const char* y = thumbWhy();
  logMsg("Main camera: couldn't measure the Moon in %s (%s).", thumbName(), y[0] ? y : "no clear edge");
  if (++mcBadReads > 2 || !shootStart()) { mcQuietEnd("the Preview couldn't be read. The Wi-Fi here may be slow."); return true; }
  mc.shoot = true; mc.holdAt = millis();
  mcSay("That Preview couldn't be read. Taking another.");
  return true;
}

// The finder's own Preview: saved, the thumbnail is looked for at once; refused or failed, the user takes it.
static void mcShootPoll() {
  if (!mc.shoot) return;
  const int r = shootPoll();
  if (r < 0 && mc.quiet) { char why[150]; snprintf(why, sizeof(why), "%s.", r == -2 ? "the Preview was stopped" : shootMsg()); mcQuietEnd(why); return; }
  if (r > 0) { mc.shoot = false; mc.ownShot = true; mc.canShoot = true; mc.ownDefault = shootUsedDefault(); thumbLookNow(); mcSay("Preview saved: reading it."); }
  else if (r == -2) mc.shoot = false;  // stopped
  else if (r < 0) {
    mc.shoot = false;
    if (shootLongExp()) mcSay("%s", shootMsg());
    else mcSay("The finder couldn't take the Preview: %s. Take a Preview in the ASIAIR app and press Save.", shootMsg());
  }
}

// A new Find, or a new calibration: the check may start once the finder holds the Sun.
void mcNewRun() {
  if (mc.st == McSt::DONE || mc.st == McSt::FAIL) mc.st = McSt::OFF;
  mc.autoArmed = true;
}

// Each loop.
void mcUpdate() {
  const bool running = mode == Mode::CENTRING || mode == Mode::CALIBRATING || mode == Mode::FINDING || mode == Mode::WAITING;
  // First-time setup: once the finder holds the Sun with no target saved, the check starts by itself.
  if (mc.st == McSt::OFF && mc.autoArmed && !targetSet() && mode == Mode::CENTRING && centredCount >= 2 && findBody == SkyBody::SUN) { mc.autoArmed = false; mcStart(); }
  if (mc.st == McSt::OFF && mc.autoArmed && targetSet() && mode == Mode::CENTRING && centredCount >= 2 && findBody == SkyBody::SUN) {
    mc.autoArmed = false;
    if (mcAutoOn && mcAutoCan()) {
      if (mcFramed) logMsg("Main camera: keeping the framing you saved (Check it now, under Settings, Main camera, centres the Sun again).");
      else { logMsg("Checking the Sun is centred in the main camera after Find."); mcStart(); mc.quiet = true; }
    }
  }
  if (mc.st == McSt::OFF && mc.autoArmed && findBody != SkyBody::SUN && mode == Mode::CENTRING && centredCount >= 2) {
    mc.autoArmed = false;
    if (mcNightWant()) { logMsg("Checking %s is centred in the main camera after Find.", bodyThe()); mcStart(); mc.quiet = true; }
    else if (!targetSet()) { logMsg("First-time setup on %s: asking on the page whether the main camera or eyepiece shows it.", bodyThe()); mcNightAsk(); }
  }
  // Holding: a look again now and then. Only when the finder takes the Previews itself (the app on Preview and idle:
  // never in a recording), nothing in front of the Sun, and not over a framing the user chose.
  const bool resting = (mc.st == McSt::OFF || mc.st == McSt::DONE) && !mc.bg && !mc.offer;
  if (mode != Mode::CENTRING || !resting) { mcLookedAt = millis(); if (mode != Mode::CENTRING) { mcFirstAgain = true; mcCloseUp = false; } }
  else if (centredCount >= 2 && millis() - mcLookedAt > (mcFirstAgain ? MC_AGAIN_FIRST_MS : MC_AGAIN_MS)) {
    mcLookedAt = millis();
    if (cfg.hold && targetSet() && findBody == SkyBody::SUN && mcAutoOn && mcAutoCan() && !mcFramed && !mcCloseUp && !coverSince && !lastSun.covered) {
      mcFirstAgain = false;
      logMsg("Checking the Sun is still centred in the main camera.");
      const McRun was = mc;
      const float worst = holdMaxErrPx; const uint32_t since = holdSinceMs;
      mcStart();
      holdMaxErrPx = worst; holdSinceMs = since;
      mcBefore = was;
      mc.quiet = mc.again = true;
      if (holdAreaArcmin > 0) centredCount = 0;  // back to the exact middle first
      mc.mOk = was.mOk; memcpy(mc.m, was.m, sizeof(mc.m));
    }
  }
  if (mc.st == McSt::DONE && mc.bg) {
    // After the user's Yes: keep reading subs while the finder holds, to offer centring.
    if (mode != Mode::CENTRING || millis() - mc.bgSince > MC_BG_MS) { mc.bg = false; mcReadClose(); return; }
    mcShootPoll();
    mcReadPoll(true);
    if (mc.newSub) { mc.newSub = false; logMsg("Main camera sub %dx%d: %s.", mcSubW, mcSubH, mcView.why); mcAfterYes(); }
    return;
  }
  if (mc.st == McSt::DONE && mc.offer && mode != Mode::CENTRING) mc.offer = false;
  if (mc.st == McSt::OFF || mc.st == McSt::DONE || mc.st == McSt::FAIL) { if (mcReading()) mcReadClose(); return; }
  if (!running) {
    if (mc.st == McSt::FRAME) { mcCancel(); return; }
    mc.st = McSt::OFF; mc.ox = mc.oy = 0;
    mcReadClose();
    mcSay("Stopped.");
    return;
  }
  const uint32_t now = millis();
  const bool held = mode == Mode::CENTRING && centredCount >= 2;
  if (mc.st == McSt::FRAME) {
#if MC_READ_SUBS
    mcReadPoll(false);
#else
    if (mcReading()) mcReadClose();  // framing is judged by eye
#endif
    return;
  }
  if (mc.st == McSt::HOLD) {
    mcReadPoll(false);
    if (!held) return;
    mcBadReads = 0;
    mc.st = McSt::SUB; mc.holdAt = now; mc.askedAt = now; mc.newSub = false; mc.asked = mc.phase == 0; mc.subsThisWait = 0;
    thumbLookNow();
    mc.ownShot = false;
    mc.shoot = mc.autoSrc && !mc.cont && shootStart();  // with the user's key, the finder takes the Preview itself
    // The page shows the question; this line is only what's extra.
    if (mc.quiet && !mc.shoot) { mcQuietEnd("the ASIAIR's command port didn't answer."); return; }
    if (!mc.autoSrc) { if (mc.spiral) mcSay("The finder moved the scope (search step %d): look again.", mc.spiral); else mcSay("%s", ""); }
    else mcPrompt();
    return;
  }
  if (mc.told && isPlanet(findBody) && now - mc.holdAt > MC_NIGHT_ASK_MS) {
    mcFail("Nobody answered for 10 minutes, so setup isn't finished. Press Find to carry on.");
    return;
  }
  // SUB: waiting for a sub taken with the finder holding at this offset.
  if (!mc.autoSrc) return;
  mcShootPoll();
  mcReadPoll(true);
  if (mc.st != McSt::SUB) return;
  if (!mc.newSub && mc.quiet && millis() - mc.holdAt > MC_QUIET_MS) { mcQuietEnd("the Preview couldn't be read."); return; }
  if (!mc.newSub) {
    // Subs stopped coming on their own: ask for one.
    if (mc.cont && now - mc.lastSubAt > 20000) { mc.cont = false; mcPrompt(); }
    if (mcReadErr[0] && now - mc.askedAt > 20000) {
      mcSay(mc.asked ? "%s: answer Yes or No." : "%s. Take a Preview and press Save again.", mcReadErr);
      mc.errShown = true;
    } else if (!mcReadErr[0] && mc.errShown) { mc.errShown = false; mcPrompt(); }  // working again
    if (mc.phase && mcReadErr[0] && now - mc.askedAt > 60000) {
      // Centring needs the saved subs: without them, keep the last place the Sun was seen.
      mc.ox = mc.phase >= 3 ? mc.sox : mc.bx; mc.oy = mc.phase >= 3 ? mc.soy : mc.by;
      mcSucceed("The Sun is in your main camera's picture. The finder couldn't read your saved subs to centre it.");
    }
    return;
  }
  mc.newSub = false;
  logMsg("Main camera sub %dx%d: %s.", mcSubW, mcSubH, mcView.why);
  const bool sunSeen = mcView.kind != MainKind::DARK && mcView.kind != MainKind::NONE;
  if (mc.quiet && mc.phase == 0 && !sunSeen) {
    mcQuietEnd("no clear Sun in its Preview. If it should be there, check it now under Settings, Main camera.");
    return;
  }
  if (mc.ownDefault && !sunSeen) {
    // The finder's own Preview at its starting exposure shows nothing: likely the exposure, not the pointing.
    // Don't search on it: ask for an exposure (the user's next saved Preview is judged, and teaches it).
    mc.ownDefault = false;
    shootDefaultFailed();
    mcSay("No Sun in the finder's Preview at its starting exposure (3 ms): that may be the exposure. Set one in the ASIAIR app that shows the Sun with your filter, then take a Preview and press Save.");
    logMsg("Main camera check: no Sun at the starting exposure; asking for an exposure rather than searching.");
    return;
  }
  mc.ownDefault = false;
#if !MC_READ_SUBS
  if (!mcRaw && !mcView.edge && mcView.kind == MainKind::DARK && mc.phase == 0) {
    // Only the stretched thumbnail could be read, and it looks the same with the Sun filling it as with no Sun.
    mc.asked = true;
    mcSay("The finder couldn't tell whether the Sun is in your last Preview: answer Yes or No.");
    logMsg("Main camera: thumbnail only, and no edge in it: asking on the page.");
    return;
  }
#endif
  mcJudge(mcView.kind != MainKind::DARK && mcView.kind != MainKind::NONE, true);
}

// The check is waiting on the main camera (the mount search keeps off the network meanwhile).
// While it reads or waits for Previews the Sun must sit right on the finder's target: they're measured from there.
bool mcNeedsExact() { return mcBusy() || mc.st == McSt::FRAME || mc.bg || mc.offer; }
bool mcBusy() { return mc.st == McSt::HOLD || mc.st == McSt::SUB; }

// For /status.
void mcStatusJson(String& out) {
  out += "{\"st\":\""; out += mcStName(mc.st); out += "\",\"msg\":"; jsonStr(out, mc.msg);
  out += ",\"auto\":"; out += mc.autoSrc ? "true" : "false";
  out += ",\"shoot\":"; out += mc.shoot ? "true" : "false";
  out += ",\"cont\":"; out += mc.cont ? "true" : "false";
  out += ",\"ask\":"; out += mc.st == McSt::SUB && mc.asked ? "true" : "false";
  out += ",\"quiet\":"; out += mc.quiet ? "true" : "false";
  out += ",\"again\":"; out += mc.again && mcBusy() ? "true" : "false";
  out += ",\"warn\":"; out += mc.warn ? "true" : "false";
  out += ",\"after\":"; out += !mcAutoCan() ? -1 : mcAutoOn ? 1 : 0;  // the check after each Find: -1 can't here
  out += ",\"framed\":"; out += mcFramed ? "true" : "false";
  out += ",\"offer\":"; out += mc.offer ? "true" : "false";
  out += ",\"bg\":"; out += mc.bg ? "true" : "false";
  out += ",\"pic\":"; out += mc.mOk ? "true" : "false";
  out += ",\"hand\":"; out += mc.hand && mc.st == McSt::FRAME ? "true" : "false";
  out += ",\"subs\":"; out += mcSubsRead;
  out += ",\"step\":"; out += mc.phase ? 0 : mc.spiral;     // search step (the page shows it as what's happening)
  out += ",\"move\":"; out += mc.phase ? mc.tries : 0;      // centring move
  out += ",\"kind\":\""; out += mainKindName(mcView.kind); out += "\"";
  out += ",\"w\":"; out += mcSubW; out += ",\"h\":"; out += mcSubH;
  out += ",\"cx\":"; out += String(mcView.cx, 0); out += ",\"cy\":"; out += String(mcView.cy, 0);
  out += ",\"r\":"; out += String(mcView.r, 0);
  out += ",\"off\":"; out += String(hypotf(mc.ox, mc.oy) * arcsecPerPx() / 60, 1);
  out += ",\"crop\":"; out += mcSubW && mcCropped() ? "true" : "false";
  out += ",\"err\":"; jsonStr(out, mcReadErr);
  out += "}";
}

// /mainsub: the last sub as an 8-bit grid (2 bytes width, 2 bytes height, then the cells), for the page.
void handleMainSub() {
  if (!mcGrid.sum || !mcGrid.full()) { server.send(404, "text/plain", "no sub yet"); return; }
  const int n = mcGrid.gw * mcGrid.gh;
  uint8_t* b = (uint8_t*)malloc(n + 4);
  if (!b) { server.send(500, "text/plain", "no memory"); return; }
  b[0] = mcGrid.gw & 255; b[1] = mcGrid.gw >> 8; b[2] = mcGrid.gh & 255; b[3] = mcGrid.gh >> 8;
  const float lo = mcView.lo, span = max(1.0f, (mcView.kind == MainKind::FILLED ? mcView.hi * 1.05f : mcView.hi) - lo);
  for (int j = 0; j < mcGrid.gh; j++)
    for (int i = 0; i < mcGrid.gw; i++) b[4 + j * mcGrid.gw + i] = (uint8_t)constrain((int)((mcGrid.cell(i, j) - lo) * 255 / span), 0, 255);
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "application/octet-stream", (const char*)b, n + 4);
  free(b);
}

