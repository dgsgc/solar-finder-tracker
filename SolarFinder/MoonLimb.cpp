#include "MoonLimb.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr int MAX_EDGE = 1024;
constexpr int MIN_CONTRAST = 30;

struct Edge { float x, y; signed char fx, fy; };  // position; the way the brightness falls (lit to dark)

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Sub-pixel edge on one line of pixels (a row or a column) read through get(i), near the lit pixel i0 at the end
// of a bright run, going outward in direction dir: the steepest fall in brightness, to a fraction of a pixel (a
// parabola through the three largest steps). For a blurred edge that is the edge itself, however the brightness
// varies inside (the Moon's lit limb is brighter than its middle, which biases a half-brightness rule outward).
template <class Get>
bool edgeOnLine(Get get, int n, int i0, int dir, int minStep, float* pos) {
  // Steps g(k) = v(i0 + k dir) - v(i0 + (k+1) dir) for k = -3..3; the edge is at k + 0.5 of the largest.
  float g[7];
  for (int k = -3; k <= 3; k++) {
    const int a = i0 + k * dir, b = a + dir;
    if (a < 0 || a >= n || b < 0 || b >= n) return false;  // too near the frame's edge
    g[k + 3] = (float)(get(a) - get(b));
  }
  int km = 1;
  for (int k = 2; k <= 5; k++)
    if (g[k] > g[km]) km = k;
  const float g0 = g[km], gm = g[km - 1], gp = g[km + 1];
  if (g0 < minStep) return false;
  const float den = gm - 2 * g0 + gp;
  float d = den < 0 ? 0.5f * (gm - gp) / den : 0.0f;
  if (d > 0.5f) d = 0.5f;
  if (d < -0.5f) d = -0.5f;
  *pos = i0 + dir * ((km - 3) + 0.5f + d);
  return true;
}

struct Circle { double x, y, r; };

// On the lit limb the brightness falls going away from the centre. On a crescent's terminator it rises (the lit
// part is outside it), so those points can never count as limb.
inline bool fallsOutward(const Edge& e, const Circle& c) { return (e.x - c.x) * e.fx + (e.y - c.y) * e.fy > 0; }

bool circleFrom3(const Edge& a, const Edge& b, const Edge& c, Circle* out) {
  const double ax = a.x, ay = a.y, bx = b.x, by = b.y, cx = c.x, cy = c.y;
  const double d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
  if (fabs(d) < 1e-6) return false;
  const double a2 = ax * ax + ay * ay, b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
  out->x = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
  out->y = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
  out->r = sqrt((ax - out->x) * (ax - out->x) + (ay - out->y) * (ay - out->y));
  return true;
}

// Geometric least squares (Gauss-Newton) on the points marked in use; radius held at r if holdR.
bool refine(const Edge* e, const bool* use, int n, Circle* c, bool holdR) {
  for (int it = 0; it < 15; it++) {
    double A[3][3] = {{0}}, B[3] = {0};
    int m = 0;
    for (int i = 0; i < n; i++) {
      if (!use[i]) continue;
      const double dx = e[i].x - c->x, dy = e[i].y - c->y, d = sqrt(dx * dx + dy * dy);
      if (d < 1e-9) continue;
      const double J[3] = {-dx / d, -dy / d, -1.0};  // d(residual)/d(x, y, r), residual = d - r
      const double res = d - c->r;
      const int k = holdR ? 2 : 3;
      for (int p = 0; p < k; p++) {
        B[p] -= J[p] * res;
        for (int q = 0; q < k; q++) A[p][q] += J[p] * J[q];
      }
      m++;
    }
    if (m < 5) return false;
    double s[3] = {0};
    if (holdR) {
      const double det = A[0][0] * A[1][1] - A[0][1] * A[1][0];
      if (fabs(det) < 1e-12) return false;
      s[0] = (B[0] * A[1][1] - B[1] * A[0][1]) / det;
      s[1] = (A[0][0] * B[1] - A[1][0] * B[0]) / det;
    } else {
      // 3x3 solve by Cramer's rule.
      auto det3 = [](double M[3][3]) {
        return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
               M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
      };
      const double D = det3(A);
      if (fabs(D) < 1e-12) return false;
      for (int col = 0; col < 3; col++) {
        double M[3][3];
        memcpy(M, A, sizeof M);
        for (int row = 0; row < 3; row++) M[row][col] = B[row];
        s[col] = det3(M) / D;
      }
    }
    c->x += s[0];
    c->y += s[1];
    c->r += s[2];
    if (fabs(s[0]) + fabs(s[1]) + fabs(s[2]) < 1e-5) break;
  }
  return c->r > 0;
}

}  // namespace

MoonLimbResult fitMoonLimb(const uint8_t* img, int w, int h, float expD) {
  MoonLimbResult r;
  const int n = w * h;

  // Background (median) and peak (brightest 4x4 block), as detectSun does.
  static uint32_t hist[256];
  memset(hist, 0, sizeof(hist));
  for (int i = 0; i < n; i++) hist[img[i]]++;
  uint32_t acc = 0;
  int bg = 0;
  for (; bg < 255; bg++) {
    acc += hist[bg];
    if (acc >= (uint32_t)n / 2) break;
  }
  constexpr int B = 4;
  int best = -1, bx = 0, by = 0;
  for (int j = 0; j < h / B; j++)
    for (int i = 0; i < w / B; i++) {
      const uint8_t* p = img + (j * B) * w + i * B;
      int s = 0;
      for (int yy = 0; yy < B; yy++)
        for (int xx = 0; xx < B; xx++) s += p[yy * w + xx];
      if (s > best) { best = s; bx = i; by = j; }
    }
  const int peak = best / (B * B);
  r.bg = bg;
  r.peak = peak;
  if (peak - bg < MIN_CONTRAST) { r.reason = "no bright object in view"; return r; }
  const int thr = bg + (peak - bg) / 2;

  // Window round the brightest block, big enough for the whole disc whichever side is lit.
  const float diam = expD > 0 ? expD : 40.0f;
  const int half = (int)(diam * 1.3f + 4);
  const int cx = bx * B + B / 2, cy = by * B + B / 2;
  const int x0 = clampi(cx - half, 0, w - 1), x1 = clampi(cx + half, 0, w - 1);
  const int y0 = clampi(cy - half, 0, h - 1), y1 = clampi(cy + half, 0, h - 1);

  // Lit centroid (for reference) and the bright area's box.
  double sw = 0, sx = 0, sy = 0;
  int minX = w, maxX = -1, minY = h, maxY = -1;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const int v = img[y * w + x];
      if (v <= thr) continue;
      sw += v - thr; sx += (v - thr) * (double)x; sy += (v - thr) * (double)y;
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
  if (sw <= 0) { r.reason = "no bright object in view"; return r; }
  r.litX = (float)(sx / sw);
  r.litY = (float)(sy / sw);
  // The lit area's middle, every pixel above a quarter of the peak counted alike (for which side is lit).
  const int quarter = bg + (peak - bg) / 4;
  double ax = 0, ay = 0;
  int an = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (img[y * w + x] > quarter) { ax += x; ay += y; an++; }
  const double areaX = ax / an, areaY = ay / an;

  // Edge points. Along each row, the left and right ends of each run above the threshold; along each column, the
  // top and bottom ends. Each edge is kept only from the direction that crosses it more squarely (local gradient).
  // Taken on first use (12 kB), not fixed: a finder that never looks at the Moon keeps that RAM (see PointFind.cpp).
  static Edge* edges = nullptr;
  if (!edges) edges = (Edge*)malloc(MAX_EDGE * sizeof(Edge));
  if (!edges) { r.reason = "no memory for the Moon fit"; return r; }
  int ne = 0;
  const int minStep = (peak - bg) / 10;  // a real edge falls this much from one pixel to the next
  auto px = [&](int x, int y) { return (int)img[clampi(y, 0, h - 1) * w + clampi(x, 0, w - 1)]; };
  auto gradX = [&](int x, int y) { return px(x + 1, y - 1) + 2 * px(x + 1, y) + px(x + 1, y + 1) - px(x - 1, y - 1) - 2 * px(x - 1, y) - px(x - 1, y + 1); };
  auto gradY = [&](int x, int y) { return px(x - 1, y + 1) + 2 * px(x, y + 1) + px(x + 1, y + 1) - px(x - 1, y - 1) - 2 * px(x, y - 1) - px(x + 1, y - 1); };
  const int m = 3;
  for (int y = (minY - m > y0 ? minY - m : y0); y <= (maxY + m < y1 ? maxY + m : y1) && ne < MAX_EDGE; y++) {
    const uint8_t* row = img + y * w;
    auto get = [&](int i) { return (int)row[i]; };
    for (int x = x0; x < x1 && ne < MAX_EDGE; x++) {
      const bool a = row[x] > thr, b = row[x + 1] > thr;
      if (a == b) continue;
      const int lit = a ? x : x + 1, dir = a ? 1 : -1;
      const int gx = gradX(lit, y), gy = gradY(lit, y);
      if (abs(gx) < abs(gy)) continue;
      float pos;
      if (edgeOnLine(get, w, lit, dir, minStep, &pos)) edges[ne++] = {pos, (float)y, (signed char)dir, 0};
    }
  }
  for (int x = (minX - m > x0 ? minX - m : x0); x <= (maxX + m < x1 ? maxX + m : x1) && ne < MAX_EDGE; x++) {
    auto get = [&](int i) { return (int)img[i * w + x]; };
    for (int y = y0; y < y1 && ne < MAX_EDGE; y++) {
      const bool a = img[y * w + x] > thr, b = img[(y + 1) * w + x] > thr;
      if (a == b) continue;
      const int lit = a ? y : y + 1, dir = a ? 1 : -1;
      const int gx = gradX(x, lit), gy = gradY(x, lit);
      if (abs(gy) <= abs(gx)) continue;
      float pos;
      if (edgeOnLine(get, h, lit, dir, minStep, &pos)) edges[ne++] = {(float)x, pos, 0, (signed char)dir};
    }
  }
  r.edgePoints = ne;
  if (ne < 12) { r.reason = "too few edge points"; return r; }
  auto usable = [&](const Edge& e, const Circle& c) { return fallsOutward(e, c); };

  // Robust circle: samples of three points; score = points on the circle, less a penalty for points outside it
  // (nothing lit lies outside the true limb), and only radii near the expected one.
  const double tol = 0.8;
  const double rMin = expD > 0 ? 0.35 * expD : 6, rMax = expD > 0 ? 0.65 * expD : 0.6 * (x1 - x0);
  uint32_t seed = 12345u + (uint32_t)ne;
  auto rnd = [&](int k) { seed = seed * 1664525u + 1013904223u; return (int)((seed >> 8) % (uint32_t)k); };
  Circle bestC = {0, 0, 0};
  double bestScore = -1e9;
  for (int it = 0; it < 400; it++) {
    const int i = rnd(ne), j = rnd(ne), k = rnd(ne);
    if (i == j || j == k || i == k) continue;
    Circle c;
    if (!circleFrom3(edges[i], edges[j], edges[k], &c) || c.r < rMin || c.r > rMax) continue;
    int on = 0, out = 0;
    for (int q = 0; q < ne; q++) {
      if (!usable(edges[q], c)) continue;
      const double d = hypot(edges[q].x - c.x, edges[q].y - c.y) - c.r;
      if (fabs(d) <= tol) on++;
      else if (d > tol) out++;
    }
    double score = on - 3.0 * out;
    if (expD > 0) score -= 0.5 * fabs(c.r - expD / 2) / (0.05 * expD / 2) * (on / 20.0);  // mild pull to expected r
    if (score > bestScore) { bestScore = score; bestC = c; }
  }
  if (bestC.r <= 0) { r.reason = "no circle fits the edge"; return r; }

  // Least squares on the points near that circle. Near the cusps the terminator comes within a pixel of the limb
  // (and over the whole dark side when nearly full), so once the lit side is known, only limb points within
  // LIMB_HALF_ANGLE of the middle of the lit limb are used. The lit side is the way the lit area's middle (every
  // pixel above a quarter of the peak counted alike, so the bright limb and the dark maria hardly move it) lies
  // off the centre. Only an exactly full Moon, with the lit area's middle at the centre, keeps all the points.
  constexpr double LIMB_HALF_ANGLE = 65.0 * M_PI / 180.0;
  static bool use[MAX_EDGE];
  Circle c = bestC;
  bool held = false;
  for (int pass = 0; pass < 3; pass++) {
    const double band = pass == 0 ? 1.2 : 0.8;
    const double ox = areaX - c.x, oy = areaY - c.y;
    const bool sided = pass > 0 && hypot(ox, oy) > 0.01 * c.r;  // harmless at full Moon: its limb is all round
    const double litAng = atan2(oy, ox);
    int k = 0;
    for (int q = 0; q < ne; q++) {
      const double dx = edges[q].x - c.x, dy = edges[q].y - c.y;
      use[q] = fabs(hypot(dx, dy) - c.r) <= band && usable(edges[q], c);
      if (use[q] && sided) {
        double da = atan2(dy, dx) - litAng;
        while (da > M_PI) da -= 2 * M_PI;
        while (da < -M_PI) da += 2 * M_PI;
        use[q] = fabs(da) <= LIMB_HALF_ANGLE;
      }
      k += use[q];
    }
    if (k < 8) { r.reason = "too few limb points"; return r; }
    Circle f = c;
    // The radius is left free: the lit limb is always a half circle, which fixes it. It is held to the expected
    // one only if the free fit fails or strays far (more than 25%).
    if (!refine(edges, use, ne, &f, false) || (expD > 0 && fabs(f.r - expD / 2) > 0.25 * expD / 2)) {
      if (expD <= 0) { r.reason = "circle fit failed"; return r; }
      f = c;
      f.r = expD / 2;
      if (!refine(edges, use, ne, &f, true)) { r.reason = "circle fit failed"; return r; }
      held = true;
    } else {
      held = false;
    }
    c = f;
  }

  double ss = 0;
  int k = 0;
  for (int q = 0; q < ne; q++)
    if (use[q]) {
      const double d = hypot(edges[q].x - c.x, edges[q].y - c.y) - c.r;
      ss += d * d;
      k++;
    }
  r.found = true;
  r.x = (float)c.x;
  r.y = (float)c.y;
  r.r = (float)c.r;
  r.radiusHeld = held;
  r.limbPoints = k;
  r.rmsPx = (float)sqrt(ss / k);
  return r;
}
