// What a sub from the main camera shows (MainView.h).
#include "MainView.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>

// Through a solar filter a sub with no Sun in it sits near the camera's black level; any part of the
// disc is far brighter. With no dark sub seen yet, this level (16-bit) separates the two.
// NOT YET CHECKED ON A REAL ASIAIR: confirm with real subs.
constexpr float MV_BRIGHT = 6000;

bool MainGrid::begin(int w_, int h_) {
  end();
  if (w_ <= 0 || h_ <= 0) return false;
  w = w_; h = h_;
  const int big = w > h ? w : h;
  bs = (big + MV_GRID - 1) / MV_GRID;
  if (bs < 1) bs = 1;
  gw = (w + bs - 1) / bs; gh = (h + bs - 1) / bs;
  sum = (uint32_t*)calloc((size_t)gw * gh, sizeof(uint32_t));
  if (!sum) { gw = gh = 0; return false; }
  x = y = col = colIn = 0;
  rowp = sum;
  return true;
}

void MainGrid::end() { free(sum); sum = nullptr; rowp = nullptr; gw = gh = 0; }

float MainGrid::cell(int i, int j) const {
  const int cw = std::min(bs, w - i * bs), ch = std::min(bs, h - j * bs);
  return cw > 0 && ch > 0 ? (float)sum[j * gw + i] / (cw * ch) : 0;
}

const char* mainKindName(MainKind k) {
  switch (k) {
    case MainKind::DARK: return "dark";
    case MainKind::FILLED: return "filled";
    case MainKind::DISC: return "disc";
    case MainKind::PARTIAL: return "partial";
    default: return "none";
  }
}

// Circle through points, least squares (Kasa): x^2 + y^2 + D x + E y + F = 0.
static bool fitCircle(const float* px, const float* py, int n, float* cx, float* cy, float* r, float* rms, float* span) {
  if (n < 8) return false;
  double mx = 0, my = 0;
  for (int i = 0; i < n; i++) { mx += px[i]; my += py[i]; }
  mx /= n; my /= n;  // centred, for precision
  double suu = 0, svv = 0, suv = 0, suuu = 0, svvv = 0, suvv = 0, svuu = 0;
  for (int i = 0; i < n; i++) {
    const double u = px[i] - mx, v = py[i] - my;
    suu += u * u; svv += v * v; suv += u * v;
    suuu += u * u * u; svvv += v * v * v; suvv += u * v * v; svuu += v * u * u;
  }
  const double det = suu * svv - suv * suv;
  if (fabs(det) < 1e-9) return false;
  const double a = 0.5 * (suuu + suvv), b = 0.5 * (svvv + svuu);
  const double uc = (a * svv - b * suv) / det, vc = (b * suu - a * suv) / det;
  const double rr = uc * uc + vc * vc + (suu + svv) / n;
  if (rr <= 0) return false;
  *cx = (float)(uc + mx); *cy = (float)(vc + my); *r = (float)sqrt(rr);
  double e2 = 0;
  float* ang = (float*)malloc(sizeof(float) * n);
  for (int i = 0; i < n; i++) {
    const double dx = px[i] - *cx, dy = py[i] - *cy, d = sqrt(dx * dx + dy * dy) - *r;
    e2 += d * d;
    if (ang) ang[i] = (float)atan2(dy, dx);
  }
  *rms = (float)sqrt(e2 / n);
  *span = 0;
  if (ang) {
    std::sort(ang, ang + n);
    float gap = ang[0] + 2 * (float)M_PI - ang[n - 1];
    for (int i = 1; i < n; i++) gap = std::max(gap, ang[i] - ang[i - 1]);
    *span = 2 * (float)M_PI - gap;
    free(ang);
  }
  return true;
}

MainView mainAnalyse(const MainGrid& g, float darkRef, float brightIn) {
  MainView v;
  const int n = g.gw * g.gh;
  if (!g.sum || n < 4) { v.why = "no picture"; return v; }
  float* m = (float*)malloc(sizeof(float) * n);
  float* s = (float*)malloc(sizeof(float) * n);
  if (!m || !s) { free(m); free(s); v.why = "out of memory"; return v; }
  for (int j = 0; j < g.gh; j++)
    for (int i = 0; i < g.gw; i++) m[j * g.gw + i] = g.cell(i, j);
  memcpy(s, m, sizeof(float) * n);
  auto pct = [&](float p) { const int k = std::min(n - 1, (int)(p * n)); std::nth_element(s, s + k, s + n); return s[k]; };
  v.lo = pct(0.05f); v.med = pct(0.5f); v.hi = pct(0.99f);
  free(s);
  const float bright = brightIn > 0 ? brightIn : darkRef > 0 ? 3 * darkRef + 500 : MV_BRIGHT;
  if (brightIn > 0 && v.hi < bright) { v.kind = MainKind::DARK; v.why = "no clear Sun in the picture"; free(m); return v; }
  if (v.lo > bright) { v.kind = MainKind::FILLED; v.sunCells = n; v.why = "the Sun fills the picture"; free(m); return v; }
  if (v.hi - v.lo < std::max(0.2f * v.hi, 300.0f)) {  // the same all over
    v.kind = v.med > bright ? MainKind::FILLED : MainKind::DARK;
    v.sunCells = v.kind == MainKind::FILLED ? n : 0;
    v.why = v.kind == MainKind::FILLED ? "the Sun fills the picture" : "no Sun in the picture";
    free(m);
    return v;
  }
  const float t = 0.5f * (v.lo + v.hi);
  bool touches = false;
  double wx = 0, wy = 0, ws = 0, area = 0;
  for (int j = 0; j < g.gh; j++)
    for (int i = 0; i < g.gw; i++) {
      const float c = m[j * g.gw + i];
      area += std::min(1.0f, std::max(0.0f, (c - v.lo) / (v.hi - v.lo)));
      if (c <= t) continue;
      v.sunCells++;
      if (i == 0 || j == 0 || i == g.gw - 1 || j == g.gh - 1) touches = true;
      const float wgt = c - v.lo;
      wx += wgt * (i + 0.5) * g.bs; wy += wgt * (j + 0.5) * g.bs; ws += wgt;
    }
  if (v.sunCells < 3 || ws <= 0) { v.kind = MainKind::DARK; v.why = "no Sun in the picture"; free(m); return v; }
  if (v.sunCells > 0.97f * n) { v.kind = MainKind::FILLED; v.why = "the Sun fills the picture"; free(m); return v; }
  v.cx = (float)(wx / ws); v.cy = (float)(wy / ws);
  if (!touches) {
    v.kind = MainKind::DISC;
    v.r = (float)sqrt(area * g.bs * g.bs / M_PI);
    v.why = "the whole disc is in the picture";
    free(m);
    return v;
  }
  // Part of the disc: fit a circle to its edge (not to the picture's border).
  v.kind = MainKind::PARTIAL;
  v.why = "part of the Sun is in the picture";
  const int maxPts = 4 * (g.gw + g.gh) * 2;
  float* ex = (float*)malloc(sizeof(float) * maxPts);
  float* ey = (float*)malloc(sizeof(float) * maxPts);
  int k = 0;
  if (ex && ey) {
    static const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
    for (int j = 0; j < g.gh && k < maxPts; j++)
      for (int i = 0; i < g.gw && k < maxPts; i++) {
        const float c = m[j * g.gw + i];
        if (c <= t) continue;
        for (int d = 0; d < 4 && k < maxPts; d++) {
          const int i2 = i + di[d], j2 = j + dj[d];
          if (i2 < 0 || j2 < 0 || i2 >= g.gw || j2 >= g.gh) continue;
          const float c2 = m[j2 * g.gw + i2];
          if (c2 > t) continue;
          const float f = (c - t) / (c - c2);  // where the level crosses t between the two cell centres
          ex[k] = ((i + 0.5f) + f * di[d]) * g.bs;
          ey[k] = ((j + 0.5f) + f * dj[d]) * g.bs;
          k++;
        }
      }
    v.edgePts = k;
    float cx, cy, r, rms, span;
    if (fitCircle(ex, ey, k, &cx, &cy, &r, &rms, &span) && rms <= std::max(1.0f * g.bs, 0.03f * r) && span >= 0.6f &&
        r < 20.0f * std::max(g.w, g.h)) {
      v.cx = cx; v.cy = cy; v.r = r;
      v.why = "part of the Sun is in the picture; its edge gives the centre";
    }
  }
  free(ex); free(ey); free(m);
  return v;
}
