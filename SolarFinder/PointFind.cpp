#include "PointFind.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr int MAX_RADIUS = 400;  // the whole 800 x 600 frame (160 until 27 Dec 2026: Jupiter, 5 deg down in the picture, wasn't looked at)
constexpr int WIN = 2 * MAX_RADIUS + 1;
constexpr int TILE = 16;
constexpr int MAX_TILES = (WIN + TILE - 1) / TILE;

int medianOf(const uint8_t* img, int w, int x0, int y0, int x1, int y1) {
  uint16_t hist[256];
  memset(hist, 0, sizeof hist);
  int n = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) { hist[img[y * w + x]]++; n++; }
  int acc = 0, v = 0;
  for (; v < 255; v++) {
    acc += hist[v];
    if (2 * acc >= n) break;
  }
  return v;
}

}  // namespace

PointFindResult findPoint(const uint8_t* img, int w, int h, float cxf, float cyf, int radius, const float* starXY,
                          int nStars, float starTol, int maxArea) {
  PointFindResult r;
  if (radius > MAX_RADIUS) radius = MAX_RADIUS;
  const int cx = (int)lroundf(cxf), cy = (int)lroundf(cyf);
  const int x0 = cx - radius < 0 ? 0 : cx - radius, x1 = cx + radius > w - 1 ? w - 1 : cx + radius;
  const int y0 = cy - radius < 0 ? 0 : cy - radius, y1 = cy + radius > h - 1 ? h - 1 : cy + radius;
  if (x1 - x0 < 8 || y1 - y0 < 8) { r.reason = "window outside the frame"; return r; }
  const int ww = x1 - x0 + 1, wh = y1 - y0 + 1;

  // 1. Background: tile medians, joined bilinearly between tile centres.
  static float (*tile)[MAX_TILES] = nullptr;  // taken on first use, as the buffers below
  if (!tile) tile = (float (*)[MAX_TILES])malloc(sizeof(float) * MAX_TILES * MAX_TILES);
  if (!tile) { r.reason = "no memory for the point finder"; return r; }
  const int tx = (ww + TILE - 1) / TILE, ty = (wh + TILE - 1) / TILE;
  for (int j = 0; j < ty; j++)
    for (int i = 0; i < tx; i++) {
      const int ax = x0 + i * TILE, ay = y0 + j * TILE;
      tile[j][i] = (float)medianOf(img, w, ax, ay, ax + TILE - 1 > x1 ? x1 : ax + TILE - 1, ay + TILE - 1 > y1 ? y1 : ay + TILE - 1);
    }
  auto bgAt = [&](int x, int y) {
    float fx = (x - x0 + 0.5f) / TILE - 0.5f, fy = (y - y0 + 0.5f) / TILE - 0.5f;
    if (fx < 0) fx = 0;
    if (fy < 0) fy = 0;
    if (fx > tx - 1) fx = (float)(tx - 1);
    if (fy > ty - 1) fy = (float)(ty - 1);
    const int i = (int)fx, j = (int)fy;
    const int i1 = i + 1 < tx ? i + 1 : i, j1 = j + 1 < ty ? j + 1 : j;
    const float u = fx - i, v = fy - j;
    return (1 - v) * ((1 - u) * tile[j][i] + u * tile[j][i1]) + v * ((1 - u) * tile[j1][i] + u * tile[j1][i1]);
  };
  // Noise: median absolute deviation of what's left (in quarter levels).
  static uint32_t dev[512];  // 32 bits: on a black sky most of the 103,041 pixels fall in one bin (26 Dec 2026: 16 wrapped round)
  memset(dev, 0, sizeof dev);
  double bsum = 0;
  const int every = ww * wh > 160000 ? 2 : 1;  // a quarter of a big window's pixels are plenty for the noise
  int n = 0;
  for (int y = y0; y <= y1; y += every)
    for (int x = x0; x <= x1; x += every, n++) {
      const float b = bgAt(x, y);
      bsum += b;
      int d = (int)lroundf(fabsf(img[y * w + x] - b) * 4);
      dev[d > 511 ? 511 : d]++;
    }
  int acc = 0, mad = 0;
  for (; mad < 511; mad++) {
    acc += dev[mad];
    if (2 * acc >= n) break;
  }
  r.bg = (float)(bsum / n);
  r.noise = 1.4826f * (mad + 0.5f) / 4.0f;
  if (r.noise < 0.5f) r.noise = 0.5f;  // a perfectly flat (quantised) frame
  const float thr = 5.0f * r.noise > 3.0f ? 5.0f * r.noise : 3.0f;

  // 2. Groups of pixels above the threshold (flood fill, 8-connected).
  // The work buffers (97 kB) are taken on first use, not fixed: a finder that never looks for a planet keeps that RAM
  // (the ESP32-CAM has no PSRAM). On the S3 an allocation this size comes from PSRAM.
  constexpr size_t SEEN_WORDS = (WIN * WIN + 31) / 32, STACK_LEN = 2 * 4096;
  static uint32_t* seen = nullptr;
  static int16_t* stack = nullptr;
  if (!seen) seen = (uint32_t*)malloc(SEEN_WORDS * sizeof(uint32_t));
  if (!stack) stack = (int16_t*)malloc(STACK_LEN * sizeof(int16_t));
  if (!seen || !stack) { r.reason = "no memory for the point finder"; return r; }
  memset(seen, 0, SEEN_WORDS * sizeof(uint32_t));
  float lowest = 255;  // the darkest tile: a pixel not above it by the threshold isn't above its own background either
  for (int j = 0; j < ty; j++)
    for (int i = 0; i < tx; i++) if (tile[j][i] < lowest) lowest = tile[j][i];
  auto idx = [&](int x, int y) { return (y - y0) * ww + (x - x0); };
  auto isSeen = [&](int k) { return (seen[k >> 5] >> (k & 31)) & 1u; };
  auto mark = [&](int k) { seen[k >> 5] |= 1u << (k & 31); };
  auto res = [&](int x, int y) { return img[y * w + x] - bgAt(x, y); };
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      if (img[y * w + x] <= lowest + thr) continue;
      const int k0 = idx(x, y);
      if (isSeen(k0) || res(x, y) <= thr) continue;
      int sp = 0, area = 0, px = x, py = y;
      float peak = -1;
      mark(k0);
      stack[sp++] = (int16_t)x; stack[sp++] = (int16_t)y;
      while (sp) {
        const int qy = stack[--sp], qx = stack[--sp];
        area++;
        const float v = res(qx, qy);
        if (v > peak) { peak = v; px = qx; py = qy; }
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            const int nx = qx + dx, ny = qy + dy;
            if (nx < x0 || nx > x1 || ny < y0 || ny > y1) continue;
            const int k = idx(nx, ny);
            if (isSeen(k) || res(nx, ny) <= thr) continue;
            mark(k);
            if (sp < (int)STACK_LEN - 2) { stack[sp++] = (int16_t)nx; stack[sp++] = (int16_t)ny; }
          }
      }
      if (area > maxArea) { r.glows++; continue; }
      // Hot pixels (one, or a few side by side): the pixels round the peak that are below the threshold carry
      // hardly any light, where a real point, spread by the lens, always lights them.
      float ring = 0;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          if (!dx && !dy) continue;
          const int nx = px + dx, ny = py + dy;
          if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
          const float v = res(nx, ny);
          if (v <= thr && v > ring) ring = v;
        }
      if (area <= 4 && ring < 0.1f * peak) { r.hotPixels++; continue; }
      // 3. Centre: brightness-weighted over 5 x 5 round the brightest pixel.
      double sw = 0, sx = 0, sy = 0;
      for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++) {
          const int nx = px + dx, ny = py + dy;
          if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
          const float v = res(nx, ny);
          if (v <= 0) continue;
          sw += v; sx += v * nx; sy += v * ny;
        }
      if (sw <= 0 || sw < 5.0 * 5.0 * r.noise) continue;  // under 5x the noise over the box: a noise spike
      PointSource p;
      p.x = (float)(sx / sw);
      p.y = (float)(sy / sw);
      p.flux = (float)sw;
      p.peak = peak;
      p.area = area;
      for (int s = 0; s < nStars; s++) {
        const float ddx = p.x - starXY[2 * s], ddy = p.y - starXY[2 * s + 1];
        if (ddx * ddx + ddy * ddy <= starTol * starTol) { p.star = true; break; }
      }
      // Keep the POINT_MAX brightest, sorted.
      int pos = r.nPoints;
      if (pos == POINT_MAX) {
        if (p.flux <= r.points[POINT_MAX - 1].flux) continue;
        pos = POINT_MAX - 1;
      } else {
        r.nPoints++;
      }
      while (pos > 0 && r.points[pos - 1].flux < p.flux) { r.points[pos] = r.points[pos - 1]; pos--; }
      r.points[pos] = p;
    }

  // 4. The brightest point that isn't a known star.
  for (int i = 0; i < r.nPoints; i++)
    if (!r.points[i].star) { r.chosen = i; break; }
  if (r.chosen < 0) { r.reason = r.nPoints ? "only known stars in view" : "no point in view"; return r; }
  const PointSource& c = r.points[r.chosen];
  r.found = true;
  r.x = c.x;
  r.y = c.y;
  r.flux = c.flux;
  r.snr = c.flux / (r.noise * 5.0f);  // noise over the 25-pixel box
  return r;
}

int pickByStars(const PointFindResult& r, const float* off, int nStars, int w, int h, float tol, int* matched) {
  int best = r.nPoints ? 0 : -1, bestScore = 0;
  float bestMiss = 0;
  for (int i = 0; i < r.nPoints; i++) {
    int score = 0;
    float miss = 0;  // how far the matched stars are from where they should be (pixels, summed)
    for (int s = 0; s < nStars; s++) {
      const float px = r.points[i].x + off[2 * s], py = r.points[i].y + off[2 * s + 1];
      if (px < 0 || py < 0 || px > w - 1 || py > h - 1) continue;
      float d2best = tol * tol + 1;
      for (int j = 0; j < r.nPoints; j++) {
        if (j == i) continue;
        const float dx = r.points[j].x - px, dy = r.points[j].y - py, d2 = dx * dx + dy * dy;
        if (d2 < d2best) d2best = d2;
      }
      if (d2best <= tol * tol) { score++; miss += sqrtf(d2best); }
    }
    // More stars where they should be wins; with as many, the tighter fit (a chance match is looser than a real
    // one); with none, the first (the brightest).
    if (score > bestScore || (score == bestScore && score > 0 && miss < bestMiss)) { bestScore = score; bestMiss = miss; best = i; }
  }
  if (matched) *matched = bestScore;
  return best;
}
