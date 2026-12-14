#include "SunDetect.h"
#include <math.h>

SunResult detectSun(const uint8_t* img, int w, int h, float expD) {
  SunResult r;
  const int n = w * h;

  // Background: median.
  static uint32_t hist[256];
  memset(hist, 0, sizeof(hist));
  for (int i = 0; i < n; i++) hist[img[i]]++;
  uint32_t acc = 0;
  int bg = 0;
  for (; bg < 255; bg++) {
    acc += hist[bg];
    if (acc >= (uint32_t)n / 2) break;
  }

  // Peak: brightest 4x4 block.
  constexpr int B = 4;
  int best = -1, bx = 0, by = 0;
  for (int j = 0; j < h / B; j++) {
    for (int i = 0; i < w / B; i++) {
      const uint8_t* p = img + (j * B) * w + i * B;
      int s = 0;
      for (int yy = 0; yy < B; yy++)
        for (int xx = 0; xx < B; xx++) s += p[yy * w + xx];
      if (s > best) { best = s; bx = i; by = j; }
    }
  }
  const int peak = best / (B * B);
  r.bg = bg;
  r.peak = peak;
  if (peak - bg < SUN_MIN_CONTRAST) { r.reason = "no bright object in view"; return r; }

  const int thr = bg + (peak - bg) / 2;
  r.thr = thr;

  // Window around the brightest block, 3x the expected diameter.
  const int cx = bx * B + B / 2, cy = by * B + B / 2;
  const int half = max(8, (int)(expD * 1.5f + 0.5f));
  const int x0 = max(0, cx - half), x1 = min(w - 1, cx + half);
  const int y0 = max(0, cy - half), y1 = min(h - 1, cy + half);

  uint32_t total = 0;
  int area = 0, minX = w, maxX = -1, minY = h, maxY = -1;
  double sw = 0, sx = 0, sy = 0;
  for (int y = 0; y < h; y++) {
    const uint8_t* row = img + y * w;
    const bool rowIn = (y >= y0 && y <= y1);
    for (int x = 0; x < w; x++) {
      const int v = row[x];
      if (v <= thr) continue;
      total++;
      if (!rowIn || x < x0 || x > x1) continue;
      area++;
      const double wt = v - thr;
      sw += wt; sx += wt * x; sy += wt * y;
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
  }
  r.area = area;
  if (area == 0 || sw <= 0) { r.reason = "no bright object in view"; return r; }

  r.partial = (minX == 0 || minY == 0 || maxX == w - 1 || maxY == h - 1);
  const float expArea = (float)M_PI * expD * expD / 4.0f;
  const int outside = (int)total - area;

  if (total > 4.0f * expArea || area > 4.0f * expArea) { r.reason = "bright area too big (overexposed, or wrong focal length setting)"; return r; }
  if (outside > max(20, area / 4)) { r.reason = "other bright areas in view (glare, reflection or a gap in the filter?)"; return r; }
  if (area < (r.partial ? 0.1f : 0.25f) * expArea) { r.reason = "bright spot too small to be the sun"; return r; }
  if (!r.partial) {
    const int bw = maxX - minX + 1, bh = maxY - minY + 1;
    const float fill = (float)area / (bw * bh);  // a disk fills ~0.785 of its box
    const float aspect = (float)bw / bh;
    if (fill < 0.5f || aspect < 0.6f || aspect > 1.67f) { r.reason = "bright area is not round (cloud edge?)"; return r; }
  }

  r.found = true;
  r.x = (float)(sx / sw);
  r.y = (float)(sy / sw);
  r.diamPx = 2.0f * sqrtf(area / (float)M_PI);
  return r;
}
