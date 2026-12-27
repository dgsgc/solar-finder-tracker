// What a sub from the main camera shows (MainView.h).
#include "MainView.h"
#include "MoonLimb.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>

// Through a solar filter a sub with no Sun in it sits near the camera's black level; any part of the
// disc is far brighter. With no dark sub seen yet, this level (16-bit) separates the two.
// NOT YET CHECKED ON A REAL ASIAIR: confirm with real subs.
constexpr float MV_BRIGHT = 6000;

bool MainGrid::begin(int w_, int h_, int maxCells) {
  end();
  if (w_ <= 0 || h_ <= 0) return false;
  w = w_; h = h_;
  const int big = w > h ? w : h;
  bs = (big + maxCells - 1) / maxCells;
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

// ---------------- Thumbnails: the Sun by its edge ----------------
struct MvPt { float x, y, ux, uy; };  // where the picture crosses a level (cells), and the way to its bright side

static float mvAt(const float* m, int gw, int gh, float x, float y) {  // cell centres at i + 0.5
  const int i = std::min(gw - 1, std::max(0, (int)x)), j = std::min(gh - 1, std::max(0, (int)y));
  return m[j * gw + i];
}

// How much of a circle's arc inside the picture is a real edge: samples 1.5 and 3 cells either side of it.
// Returns the share of the arc with a clear step (bright inside, near the darkest level outside), and the mean step.
static float mvArc(const float* m, int gw, int gh, float cx, float cy, float r, float lo, float need, float dark,
                   float* step, float* len, bool* whole) {
  int n = 0, ok = 0, all = 0; double sum = 0;
  const int N = r > 4 * gw ? 4000 : 720;
  for (int k = 0; k < N; k++) {
    const float a = 2 * (float)M_PI * k / N, ux = cosf(a), uy = sinf(a), x = cx + r * ux, y = cy + r * uy;
    all++;
    if (x < 3 || y < 3 || x > gw - 3 || y > gh - 3) continue;
    n++;
    const float in = 0.5f * (mvAt(m, gw, gh, x - 1.5f * ux, y - 1.5f * uy) + mvAt(m, gw, gh, x - 3 * ux, y - 3 * uy));
    const float out = 0.5f * (mvAt(m, gw, gh, x + 1.5f * ux, y + 1.5f * uy) + mvAt(m, gw, gh, x + 3 * ux, y + 3 * uy));
    if (in - out >= need && out <= dark) { ok++; sum += in - out; }
  }
  *whole = n == all;
  *len = (float)n / N * 2 * (float)M_PI * r;
  *step = ok ? (float)(sum / ok) : 0;
  return n ? (float)ok / n : 0;
}

static bool mvCircle3(const MvPt& a, const MvPt& b, const MvPt& c, float* cx, float* cy, float* r) {
  const double bx = b.x - a.x, by = b.y - a.y, dx = c.x - a.x, dy = c.y - a.y, d = 2 * (bx * dy - by * dx);
  if (fabs(d) < 1e-6) return false;
  const double b2 = bx * bx + by * by, d2 = dx * dx + dy * dy;
  const double ux = (dy * b2 - by * d2) / d, uy = (bx * d2 - dx * b2) / d;
  *cx = (float)(a.x + ux); *cy = (float)(a.y + uy); *r = (float)sqrt(ux * ux + uy * uy);
  return true;
}

// The best round edge in the grid m (levels lo..hi). Fills cx, cy, r (cells) and the arc's share and length.
static bool mvFindEdge(const float* m, int gw, int gh, float lo, float hi, float minStep, float darkShare, float* bcx, float* bcy, float* br, bool* bwhole, int* bpts) {
  const float range = hi - lo;
  if (range < minStep) return false;
  constexpr int MAXP = 900;
  MvPt* p = (MvPt*)malloc(sizeof(MvPt) * MAXP);
  float* ex = (float*)malloc(sizeof(float) * MAXP);
  float* ey = (float*)malloc(sizeof(float) * MAXP);
  float best = 0;
  if (p && ex && ey) {
    static const float LV[] = {0.15f, 0.3f, 0.45f, 0.6f, 0.75f, 0.88f};
    uint32_t seed = 12345;  // the same picture always gives the same answer
    auto rnd = [&](int n) { seed = seed * 1664525u + 1013904223u; return (int)((seed >> 8) % (uint32_t)n); };
    for (float f : LV) {
      const float t = lo + f * range;
      int total = 0;
      for (int pass = 0; pass < 2; pass++) {
        // First count the crossings, then keep an even share of them.
        const int every = pass ? total / MAXP + 1 : 1;
        int k = 0, n = 0;
        for (int j = 0; j < gh; j++)
          for (int i = 0; i < gw; i++)
            for (int d = 0; d < 2; d++) {
              const int i2 = i + (d == 0), j2 = j + (d == 1);
              if (i2 >= gw || j2 >= gh) continue;
              const float a = m[j * gw + i], b = m[j2 * gw + i2];
              if ((a > t) == (b > t)) continue;
              if (pass && k % every == 0 && n < MAXP) {
                const float g = (t - a) / (b - a), s = b > a ? 1.0f : -1.0f;
                p[n++] = {i + 0.5f + (d == 0 ? g : 0), j + 0.5f + (d == 1 ? g : 0), d == 0 ? s : 0, d == 1 ? s : 0};
              }
              k++;
            }
        if (!pass) total = k; else total = n;
      }
      if (total < 10) continue;
      for (int it = 0; it < 160; it++) {
        const MvPt &a = p[rnd(total)], &b = p[rnd(total)], &c = p[rnd(total)];
        const float ab = hypotf(a.x - b.x, a.y - b.y), bc = hypotf(b.x - c.x, b.y - c.y), ac = hypotf(a.x - c.x, a.y - c.y);
        if (std::min(ab, std::min(bc, ac)) < 4) continue;
        float cx, cy, r;
        if (!mvCircle3(a, b, c, &cx, &cy, &r) || r < 3 || r > 60.0f * gw) continue;
        int k = 0;
        for (int i = 0; i < total; i++) {
          const float dx = cx - p[i].x, dy = cy - p[i].y;
          if (fabsf(hypotf(dx, dy) - r) < 1.0f && dx * p[i].ux + dy * p[i].uy > 0) k++;
        }
        if (k < 10) continue;
        // Refine on the points that agree.
        for (int ref = 0; ref < 2; ref++) {
          int q = 0;
          for (int i = 0; i < total; i++) {
            const float dx = cx - p[i].x, dy = cy - p[i].y;
            if (fabsf(hypotf(dx, dy) - r) < 1.0f && dx * p[i].ux + dy * p[i].uy > 0) { ex[q] = p[i].x; ey[q] = p[i].y; q++; }
          }
          float x2, y2, r2, rms, span;
          if (!fitCircle(ex, ey, q, &x2, &y2, &r2, &rms, &span) || r2 > 60.0f * gw) break;
          cx = x2; cy = y2; r = r2; k = q;
        }
        if (r < 3) continue;
        float step, len; bool whole;
        const float share = mvArc(m, gw, gh, cx, cy, r, lo, std::max(0.22f * range, 0.9f * minStep), lo + darkShare * range, &step, &len, &whole);
        // Enough of the arc, and a long enough arc: a sunspot or a stray patch has neither.
        if (share < 0.5f || len < (whole ? 18.0f : 0.35f * gh)) continue;
        const float score = share * step * sqrtf(len);
        if (score > best) { best = score; *bcx = cx; *bcy = cy; *br = r; *bwhole = whole; *bpts = k; }
      }
    }
  }
  free(p); free(ex); free(ey);
  return best > 0;
}

MainView mainAnalyseSub(const MainGrid& g, bool raw) {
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
  const float dark = pct(0.01f), top = pct(0.997f);  // a corner of sky, or a small Sun, still sets the levels
  free(s);
  float cx = 0, cy = 0, r = 0; bool whole = false;
  // Real pixel values: a picture with no sky anywhere can't have an edge, so sunspots and bright patches aren't tried.
  const bool noSky = raw && dark > std::max(MV_RAW_SKY, 0.25f * top);
  if (!noSky && mvFindEdge(m, g.gw, g.gh, dark, top, raw ? 1500 : 20 * 256, raw ? 0.35f : 0.72f, &cx, &cy, &r, &whole, &v.edgePts)) {
    const float mx = 0.5f * g.w, my = 0.5f * g.h;
    v.cx = cx * g.bs; v.cy = cy * g.bs; v.r = r * g.bs;
    v.kind = whole ? MainKind::DISC : MainKind::PARTIAL;
    v.why = whole ? "the whole disc is in the picture" : "part of the Sun is in the picture; its edge gives the centre";
    const float dx = v.cx - mx, dy = v.cy - my, d = hypotf(dx, dy);
    v.edge = true;
    v.in = v.r - d;
    if (d > 1e-3f) { v.nx = dx / d; v.ny = dy / d; }
    for (int i = 0; i < n; i++) if (m[i] > 0.5f * (dark + top)) v.sunCells++;
  } else if (raw ? v.med >= MV_RAW_SUN : v.lo > MV_THUMB_BRIGHT) {
    v.kind = MainKind::FILLED; v.sunCells = n; v.why = "the Sun fills the picture";
  } else {
    v.kind = MainKind::DARK; v.why = raw ? "no Sun in the picture" : "no clear Sun in the picture";
  }
  free(m);
  return v;
}

// ---------------- Night: the Moon or a planet on the ASIAIR's thumbnail ----------------
MainView mainAnalyseNight(const MainGrid& g, bool planet) {
  MainView v;
  const int gw = g.gw, gh = g.gh, n = gw * gh;
  if (!g.sum || n < 100) { v.why = "no picture"; return v; }
  uint8_t* m = (uint8_t*)malloc(n);
  if (!m) { v.why = "out of memory"; return v; }
  uint32_t h[256] = {0};
  for (int j = 0; j < gh; j++)
    for (int i = 0; i < gw; i++) { const int q = std::min(255, (int)(g.cell(i, j) / 256)); m[j * gw + i] = (uint8_t)q; h[q]++; }
  auto pct = [&](float p) { uint32_t a = 0, k = (uint32_t)(p * n); int q = 0; for (; q < 255; q++) { a += h[q]; if (a > k) break; } return q; };
  const int med = pct(0.5f), sig = std::max(1, pct(0.84f) - med);
  v.lo = pct(0.05f) * 256; v.med = med * 256; v.hi = pct(0.999f) * 256;
  v.kind = MainKind::DARK;
  if (!planet) {
    v.why = "no clear Moon in the picture";
    const MoonLimbResult r = fitMoonLimb(m, gw, gh, 0);
    free(m);
    if (r.found && r.r >= 3 && r.r < 2 * gw) {
      v.cx = r.x * g.bs; v.cy = r.y * g.bs; v.r = r.r * g.bs;
      const bool whole = r.x - r.r > 1 && r.y - r.r > 1 && r.x + r.r < gw - 2 && r.y + r.r < gh - 2;
      v.kind = whole ? MainKind::DISC : MainKind::PARTIAL;
      v.edgePts = r.limbPoints;
      v.why = whole ? "the whole Moon is in the picture" : "part of the Moon is in the picture; its edge gives the centre";
      return v;
    }
    MainView e = mainAnalyseSub(g, false);
    if (e.edge) { e.why = "the Moon's edge is in the picture"; return e; }
    return v;
  }
  v.why = "no clear planet in the picture";
  // The brightest small spot: groups of cells well above the sky, by their total light. A long trail, or anything
  // bigger than 4% of the picture (the Moon's glow, cloud), isn't one.
  const int t = std::min(250, med + std::max(40, 6 * sig));
  int* st = (int*)malloc(sizeof(int) * n);
  float best = 0;
  if (st) {
    for (int s = 0; s < n; s++) {
      if (m[s] < t) continue;
      int k = 0, area = 0, x0 = gw, x1 = 0, y0 = gh, y1 = 0;
      double wx = 0, wy = 0, ws = 0;
      st[k++] = s;
      m[s] = 0;
      while (k) {
        const int c = st[--k], x = c % gw, y = c / gw;
        const float q = g.cell(x, y) / 256 - med;
        area++; wx += q * (x + 0.5); wy += q * (y + 0.5); ws += q;
        x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            const int a = x + dx, b = y + dy;
            if (a < 0 || b < 0 || a >= gw || b >= gh || m[b * gw + a] < t) continue;
            m[b * gw + a] = 0;
            st[k++] = b * gw + a;
          }
      }
      const int longer = std::max(x1 - x0, y1 - y0) + 1, shorter = std::min(x1 - x0, y1 - y0) + 1;
      if (area > 0.04f * n || longer > 4 * shorter + 2) continue;
      if (area < 4 || ws < 300) continue;  // noise is single cells (a real 10 ms picture, 26 Dec 2026); Jupiter at 0.1 s: 8 cells
      if (ws > best) { best = (float)ws; v.cx = (float)(wx / ws) * g.bs; v.cy = (float)(wy / ws) * g.bs; v.r = sqrtf(area / (float)M_PI) * g.bs; v.sunCells = area; }
    }
    free(st);
  }
  free(m);
  if (best > 0) { v.kind = MainKind::DISC; v.why = "a planet-like spot is in the picture"; }
  return v;
}
