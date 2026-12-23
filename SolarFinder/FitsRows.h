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
