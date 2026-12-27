// A small picture (as many cells as the thumbnail) from a few rows of a saved sub, read over the file share: real
// pixel values, not stretched, for the main camera check. Plain C++, so the Mac can test it on real files.
#pragma once
#include <stdlib.h>
#include <string.h>
#include "SmbMini.h"

struct FitsHead { int w = 0, h = 0, bits = 0; long data = 0; double zero = 0, scale = 1; bool ok = false; };

static inline bool fitsKey(const char* card, const char* key) { const size_t n = strlen(key); return !strncmp(card, key, n) && (card[n] == ' ' || card[n] == '='); }
static inline FitsHead fitsHead(const uint8_t* p, size_t n) {
  FitsHead f;
  for (size_t i = 0; i + 80 <= n; i += 80) {
    char c[81]; memcpy(c, p + i, 80); c[80] = 0;
    if (fitsKey(c, "END")) { f.data = (long)((i / 2880 + 1) * 2880); break; }
    if (fitsKey(c, "BITPIX")) f.bits = atoi(c + 10);
    else if (fitsKey(c, "NAXIS1")) f.w = atoi(c + 10);
    else if (fitsKey(c, "NAXIS2")) f.h = atoi(c + 10);
    else if (fitsKey(c, "BZERO")) f.zero = atof(c + 10);
    else if (fitsKey(c, "BSCALE")) f.scale = atof(c + 10);
  }
  f.ok = f.data && f.w > 0 && f.h > 0 && (f.bits == 16 || f.bits == 8);
  return f;
}

// Fills out[w * h] (16-bit levels) from the sub at path: one row of the sub for every second row of out. row: a
// buffer of rowMax bytes. False if it can't be read, isn't a plain FITS, or isn't all there yet.
static inline bool fitsRows(SmbMini& smb, const char* path, uint16_t* out, int w, int h, uint8_t* row, size_t rowMax) {
  uint8_t fid[16]; uint64_t size = 0;
  if (!smb.openFile(path, fid, &size)) return false;
  bool ok = false;
  long n = 0;
  while (n < 5 * 2880) { const long g = smb.readAt(fid, n, row + n, 5 * 2880 - n); if (g <= 0) break; n += g; }
  const FitsHead f = fitsHead(row, n > 0 ? n : 0);
  const int by = f.bits / 8;
  if (f.ok && (size_t)f.w * by <= rowMax && f.w >= w && size >= (uint64_t)f.data + (uint64_t)f.w * f.h * by) {
    ok = true;
    for (int j = 0; j < h && ok; j += 2) {
      const int y = (int)((j + 1.0) * f.h / h) & ~1;  // even rows only: a colour camera's rows alternate
      const uint64_t at = f.data + (uint64_t)(y < f.h ? y : f.h - 1) * f.w * by;
      long got = 0;
      while (got < (long)f.w * by) { const long g = smb.readAt(fid, at + got, row + got, (size_t)f.w * by - got); if (g <= 0) { ok = false; break; } got += g; }
      if (!ok) break;
      for (int i = 0; i < w; i++) {
        const int a = (int)((long)i * f.w / w) & ~1, b = (int)((long)(i + 1) * f.w / w) & ~1;
        double s = 0; int k = 0;
        for (int x = a; x < b || x == a; x++, k++)
          s += (by == 2 ? (double)(int16_t)(row[2 * x] << 8 | row[2 * x + 1]) : (double)row[x] * 257) * (by == 2 ? f.scale : 1) + (by == 2 ? f.zero : 0);
        s /= k;
        const uint16_t v = s < 0 ? 0 : s > 65535 ? 65535 : (uint16_t)s;
        out[j * w + i] = v;
        if (j + 1 < h) out[(j + 1) * w + i] = v;
      }
    }
  }
  smb.closeFile(fid);
  return ok;
}

// The ASIAIR's thumbnail leaves out a strip at the right and the bottom of the sub, so its middle isn't the sub's: a place
// in it, times these, is the same share of the whole sub. Measured on 13 saved subs from a 2600MC Air, 27 Dec 2026, good to
// about 10 px of 6248 (without it the Moon would end up 4' off).
constexpr float THUMB_X = 0.973f, THUMB_Y = 0.986f;

// The brightest small spots of a thumbnail (grey levels), brightest first: where a planet may be. Returns how many.
static inline int thumbSpots(const uint8_t* g, int w, int h, float* xs, float* ys, int most) {
  uint32_t hist[256] = {0};
  for (int i = 0; i < w * h; i++) hist[g[i]]++;
  int med = 0; for (uint32_t a = 0; med < 255; med++) { a += hist[med]; if (a * 2 > (uint32_t)(w * h)) break; }
  int n = 0, score[16];
  if (most > 16) most = 16;
  for (int y = 1; y < h - 1; y++)
    for (int x = 1; x < w - 1; x++) {
      const int c = g[y * w + x];
      if (c < med + 35) continue;
      int s = 0; bool top = true;
      for (int b = -1; b <= 1; b++)
        for (int a = -1; a <= 1; a++) {
          const int v = g[(y + b) * w + x + a];
          if (v > c || (v == c && (b < 0 || (b == 0 && a < 0)))) top = false;
          s += v > med ? v - med : 0;
        }
      if (!top) continue;
      int k = n < most ? n++ : most;
      if (k == most) { if (s <= score[most - 1]) continue; k = most - 1; }
      for (; k > 0 && score[k - 1] < s; k--) { score[k] = score[k - 1]; xs[k] = xs[k - 1]; ys[k] = ys[k - 1]; }
      score[k] = s; xs[k] = x + 0.5f; ys[k] = y + 0.5f;
    }
  return n;
}

// Is there a planet in the sub itself where the thumbnail (tw x th) has a spot at (tx, ty)? Its light (0: no) and its
// centre in sub px. The patch is 220 px a side round where the thumbnail puts it (THUMB_X, THUMB_Y). A row in ten of it is read:
// about 10 kB. The least of three pixels of
// one colour in a row counts, so hot pixels and cosmic rays, which can outshine Jupiter in the thumbnail, don't.
static inline double fitsSpotAt(SmbMini& smb, const uint8_t fid[16], const FitsHead& f, float tx, float ty, int tw, int th,
                                uint8_t* row, size_t rowMax, float* px, float* py, bool* readOk) {
  const float cx = tx * THUMB_X * f.w / tw, cy = ty * THUMB_Y * f.h / th;
  const int m = 110;
  auto lo = [&](float c) { return c < m ? 0 : (int)(c - m) & ~1; };
  auto hi = [&](float c, int full) { return c + m > full ? full : (int)(c + m) & ~1; };
  const int x0 = lo(cx), x1 = hi(cx, f.w), y0 = lo(cy), y1 = hi(cy, f.h), w = x1 - x0;
  *readOk = true;
  if (w < 16 || y1 - y0 < 8 || (size_t)w * 2 > rowMax) return 0;
  const int zero = (int)f.zero;
  double sx = 0, sy = 0, sw = 0; int run = 0, longest = 0;
  for (int y = y0; y < y1; y += 10) {
    const uint64_t at = f.data + ((uint64_t)y * f.w + x0) * 2;
    long got = 0;
    while (got < w * 2L) { const long g = smb.readAt(fid, at + got, row + got, (size_t)(w * 2L - got)); if (g <= 0) { *readOk = false; return 0; } got += g; }
    auto v = [&](int x) { return (int)(int16_t)(row[2 * x] << 8 | row[2 * x + 1]) + zero; };
    int s[33];
    for (int i = 0; i < 33; i++) { const int q = v((int)((long)(2 * i + 1) * w / 66)); int k = i; for (; k > 0 && s[k - 1] > q; k--) s[k] = s[k - 1]; s[k] = q; }
    const int sky = s[16];
    run = 0;
    int a = v(0), b = v(1), c = v(2), d = v(3);
    for (int x = 0; x + 4 < w; x++) {
      const int e = v(x + 4), l = (a < c ? (a < e ? a : e) : (c < e ? c : e)) - sky;
      a = b; b = c; c = d; d = e;
      if (l < 1000) { run = 0; continue; }
      if (++run > longest) longest = run;
      sx += (double)l * (x0 + x + 2); sy += (double)l * y; sw += l;
    }
  }
  if (longest < 3) return 0;
  *px = (float)(sx / sw); *py = (float)(sy / sw);
  return sw;
}

// The Moon in a thumbnail (grey levels): the box round what is brighter than half way from the sky to the brightest,
// thumbnail cells. False if nothing stands out.
static inline bool thumbLit(const uint8_t* g, int w, int h, int* x0, int* y0, int* x1, int* y1) {
  uint32_t hist[256] = {0};
  for (int i = 0; i < w * h; i++) hist[g[i]]++;
  int med = 0, top = 255;
  for (uint32_t a = 0; med < 255; med++) { a += hist[med]; if (a * 2 > (uint32_t)(w * h)) break; }
  for (uint32_t a = 0; top > 0; top--) { a += hist[top]; if (a >= 12) break; }
  if (top - med < 60) return false;
  const int t = (med + top) / 2;
  *x0 = w; *y0 = h; *x1 = *y1 = -1;
  for (int y = 1; y < h - 1; y++)
    for (int x = 1; x < w - 1; x++) {
      const uint8_t* p = g + y * w + x;
      if (p[0] <= t || p[-1] <= t || p[1] <= t || p[-w] <= t || p[w] <= t) continue;  // specks don't count
      if (x < *x0) *x0 = x;
      if (x > *x1) *x1 = x;
      if (y < *y0) *y0 = y;
      if (y > *y1) *y1 = y;
    }
  return *x1 >= *x0;
}

// A square of the sub (side px, its corner at x0, y0, which may lie outside it) as n x n grey levels: one row of the sub for
// each row of cells, sky at 0. False if the link stalls: call again with the same next and sky (start at 0 and -1) to carry on
// from the row it stopped at. Also false,
// with no smb error, at a stretch that's all zeros: the ASIAIR hasn't written that part yet.
static inline bool fitsPatch(SmbMini& smb, const uint8_t fid[16], const FitsHead& f, int x0, int y0, int side, int n,
                             uint8_t* row, size_t rowMax, uint8_t* out, int* next, int* skyAt) {
  const int a = (x0 < 0 ? 0 : x0) & ~1, b = (x0 + side > f.w ? f.w : x0 + side) & ~1, w = b - a, zero = (int)f.zero;
  if (!*next) memset(out, 0, n * n);
  if (w < 16 || (size_t)w * 2 > rowMax) return false;
  int& sky = *skyAt;
  for (int& j = *next; j < n; j++) {
    const int y = (y0 + (int)((j + 0.5f) * side / n)) & ~1;
    if (y < 0 || y >= f.h) continue;
    const uint64_t at = f.data + ((uint64_t)y * f.w + a) * 2;
    long got = 0;
    while (got < w * 2L) { const long g = smb.readAt(fid, at + got, row + got, (size_t)(w * 2L - got)); if (g <= 0) return false; got += g; }
    for (int i = 0; i < n; i++) {
      const int c = x0 + (int)((long)i * side / n), d = x0 + (int)((long)(i + 1) * side / n);
      if (c < a || d > b) continue;
      long s = 0; int k = 0; bool blank = true;
      for (int x = c & ~1; x < d && x + 1 < b; x += 2) if (row[2 * (x - a)] | row[2 * (x - a) + 1]) { blank = false; break; }
      if (blank && d - c >= 8) return false;
      for (int x = c & ~1; x < d && x + 1 < b; x += 2, k++) s += (int)(int16_t)(row[2 * (x - a)] << 8 | row[2 * (x - a) + 1]) + zero;
      if (!k) continue;
      const int v = (int)(s / k);
      if (sky < 0) sky = v;  // the first cell: a corner, off the Moon
      const int q = (v - sky) / 200;  // half the range is white: the lit edge is what counts
      out[j * n + i] = q < 0 ? 0 : q > 255 ? 255 : (uint8_t)q;
    }
  }
  return true;
}
