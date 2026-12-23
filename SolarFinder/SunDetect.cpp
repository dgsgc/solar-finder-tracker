#include "SunDetect.h"
#include <math.h>

// ---- Is something in front of the disc? ----
// Looks in from outside along 72 lines for the first light: on a clear disc they all end on one circle. Whatever is in
// front can only take light away, so the disc is the circle most of them agree on with (almost) none outside it.
constexpr int EDGE_N = 72;
static bool circle3(float ax, float ay, float bx, float by, float cx, float cy, float* x, float* y, float* r) {
  const float d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
  if (fabsf(d) < 1e-3f) return false;
  const float a = ax * ax + ay * ay, b = bx * bx + by * by, c = cx * cx + cy * cy;
  *x = (a * (by - cy) + b * (cy - ay) + c * (ay - by)) / d;
  *y = (a * (cx - bx) + b * (ax - cx) + c * (bx - ax)) / d;
  *r = hypotf(ax - *x, ay - *y);
  return true;
}
static void checkCover(const uint8_t* img, int w, int h, float expD, SunResult& r) {
  const float rMin = 0.42f * expD, rMax = 0.66f * expD;  // a bright disc spreads: 36 to 42 px for 34 (22 Dec 2026)
  float ex[EDGE_N], ey[EDGE_N];
  int n = 0;
  auto at = [&](float x, float y) -> float {  // between the pixels
    const int i = (int)floorf(x), j = (int)floorf(y);
    if (i < 0 || j < 0 || i >= w - 1 || j >= h - 1) return r.bg;
    const float u = x - i, v = y - j;
    const uint8_t* p = img + j * w + i;
    return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[w] * (1 - u) + p[w + 1] * u) * v;
  };
  for (int k = 0; k < EDGE_N; k++) {
    const float a = 2 * (float)M_PI * k / EDGE_N, ux = cosf(a), uy = sinf(a);
    float last = r.bg;
    for (float t = 1.1f * expD; t > 0; t -= 0.5f) {
      const float v = at(r.x + ux * t, r.y + uy * t);
      if (v > r.thr) {
        const float q = t + (v > last ? 0.5f * (v - r.thr) / (v - last) : 0);
        ex[n] = r.x + ux * q; ey[n] = r.y + uy * q; n++;
        break;
      }
      last = v;
    }
  }
  if (n < 12) return;
  const float tol = max(0.7f, 0.025f * expD);
  if (n == EDGE_N) {  // the usual clear disc: every point the same way out, and no dark inside. Nothing more to work out.
    float sum = 0, lo = 1e9f, hi = 0;
    for (int i = 0; i < n; i++) { const float d = hypotf(ex[i] - r.x, ey[i] - r.y); sum += d; lo = min(lo, d); hi = max(hi, d); }
    const float q = 0.85f * sum / n, q2 = q * q;
    int dark = 0;
    if (hi - lo < 2 * tol)
      for (int y = max(0, (int)(r.y - q)); y <= min(h - 1, (int)(r.y + q)); y++)
        for (int x = max(0, (int)(r.x - q)); x <= min(w - 1, (int)(r.x + q)); x++)
          if ((x - r.x) * (x - r.x) + (y - r.y) * (y - r.y) <= q2 && img[y * w + x] <= r.thr) dark++;
    if (hi - lo < 2 * tol && dark <= 0.02f * (float)M_PI * q2) return;
  }
  // The circle the most edge points agree on; each one outside it counts against it.
  float bx = 0, by = 0, br = 0;
  int best = -1000000;
  static const int GAP[][2] = {{12, 24}, {24, 48}, {18, 36}, {8, 30}, {6, 14}};
  for (auto& g : GAP)
    for (int i = 0; i < n; i++) {
      float x, y, rr;
      const int j = (i + g[0] * n / EDGE_N) % n, k = (i + g[1] * n / EDGE_N) % n;
      if (!circle3(ex[i], ey[i], ex[j], ey[j], ex[k], ey[k], &x, &y, &rr) || rr < rMin || rr > rMax) continue;
      int score = 0;
      for (int m = 0; m < n; m++) {
        const float e = hypotf(ex[m] - x, ey[m] - y) - rr;
        if (fabsf(e) < tol) score++; else if (e > 0) score -= 2;
      }
      if (score > best) { best = score; bx = x; by = y; br = rr; }
    }
  if (best <= 0) { r.covered = true; r.sure = false; return; }
  // Least squares on the points that agree.
  bool on[EDGE_N];
  int nOn = 0;
  for (int it = 0; it < 6; it++) {
    double m[3][4] = {};
    nOn = 0;
    for (int i = 0; i < n; i++) {
      const float dx = ex[i] - bx, dy = ey[i] - by, d = max(1e-3f, hypotf(dx, dy)), e = d - br;
      on[i] = fabsf(e) < tol;
      if (!on[i]) continue;
      nOn++;
      const double q[3] = {dx / d, dy / d, 1};
      for (int a = 0; a < 3; a++) { for (int b = 0; b < 3; b++) m[a][b] += q[a] * q[b]; m[a][3] += q[a] * e; }
    }
    if (nOn < 8) break;
    bool ok = true;
    for (int a = 0; a < 3 && ok; a++) {
      if (fabs(m[a][a]) < 1e-6) { ok = false; break; }
      for (int b = 0; b < 3; b++) if (b != a) { const double f = m[b][a] / m[a][a]; for (int c = a; c < 4; c++) m[b][c] -= f * m[a][c]; }
    }
    if (!ok) break;
    bx += (float)(m[0][3] / m[0][0]); by += (float)(m[1][3] / m[1][1]); br += (float)(m[2][3] / m[2][2]);
  }
  // How much of the disc is dark, and the widest stretch with no edge, seen from the fitted centre.
  int dark = 0, all = 0;
  const int R = (int)(0.85f * br);
  for (int y = max(0, (int)by - R); y <= min(h - 1, (int)by + R); y++)
    for (int x = max(0, (int)bx - R); x <= min(w - 1, (int)bx + R); x++)
      if (hypotf(x - bx, y - by) <= R) { all++; if (img[y * w + x] <= r.thr) dark++; }
  bool seen[36] = {};
  for (int i = 0; i < n; i++) if (on[i]) seen[(int)((atan2f(ey[i] - by, ex[i] - bx) + (float)M_PI) / (2 * (float)M_PI) * 36) % 36] = true;
  int gap = 0, run = 0, sectors = 0;
  for (int i = 0; i < 72; i++) { if (seen[i % 36]) run = 0; else gap = max(gap, ++run); }
  for (bool q : seen) sectors += q;
  const bool clear = nOn >= 0.9f * EDGE_N && dark <= 0.02f * all && gap <= 3;
  if (clear) return;
  r.covered = true;
  r.sure = br >= rMin && br <= rMax && sectors >= 18 && gap <= 13;  // half the edge, none of it missing over 130 deg
  if (r.sure) { r.x = bx; r.y = by; r.diamPx = 2 * br; }
}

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
  const int thrLow = bg + (peak - bg) / 4;
  int area = 0, areaLow = 0, minX = w, maxX = -1, minY = h, maxY = -1;
  double sw = 0, sx = 0, sy = 0;
  for (int y = 0; y < h; y++) {
    const uint8_t* row = img + y * w;
    const bool rowIn = (y >= y0 && y <= y1);
    for (int x = 0; x < w; x++) {
      const int v = row[x];
      if (v > thrLow && rowIn && x >= x0 && x <= x1) areaLow++;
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
  if (!r.partial && area > 0.08f * expArea && area < 1.8f * expArea) {
    r.x = (float)(sx / sw); r.y = (float)(sy / sw);
    checkCover(img, w, h, expD, r);
    if (r.covered && r.sure) { r.found = true; return r; }  // enough of its edge shows: that's the Sun, whatever its shape
  }
  if (area < (r.partial ? 0.1f : 0.25f) * expArea) { r.reason = "bright spot too small to be the sun"; return r; }
  // At the frame's edge, a disc cut off is still sharp; the glare of a Sun just outside the view fades slowly, so
  // much more of it is above a quarter than above half (first real Sun, 22 Dec 2026: the glare was calibrated on).
  if (r.partial && areaLow > 1.6f * area) { r.reason = "glare at the edge of the view (the sun may be just outside it)"; return r; }
  if (!r.partial) {
    const int bw = maxX - minX + 1, bh = maxY - minY + 1;
    const float fill = (float)area / (bw * bh);  // a disk fills ~0.785 of its box
    const float aspect = (float)bw / bh;
    if (fill < 0.5f || aspect < 0.6f || aspect > 1.67f) { r.reason = "bright area is not round (cloud edge?)"; return r; }
  }

  r.found = true;
  if (r.covered) r.reason = SUN_COVERED;
  r.x = (float)(sx / sw);
  r.y = (float)(sy / sw);
  r.diamPx = 2.0f * sqrtf(area / (float)M_PI);
  return r;
}
