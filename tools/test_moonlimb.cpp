// Tests for the Moon limb fit (SolarFinder/MoonLimb.cpp) on made-up frames, run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_moonlimb.cpp ../SolarFinder/MoonLimb.cpp -o /tmp/test_moonlimb && /tmp/test_moonlimb [-v]
// (-v: one line a frame).
//
// Each frame: a sphere lit from the phase angle that gives the lit fraction, with the bright limb at an angle
// (every 30 deg), Lommel-Seeliger shading (as the real Moon; run again with flat shading, which has a hard
// terminator and no bright limb, to tell the method's errors from the shading's), three dark "maria", a faint earthshine, rendered at
// 4x4 samples a pixel, blurred (sigma 0.9 px, the lens), noise (sigma 2 levels), auto exposure to a peak near 200.
// The disc is about 33 px across, as the 16 mm lens gives (56.7"/px); centres at random fractions of a pixel.
// Reported per lit fraction: the worst and rms error of the fitted centre against the true one (pixels), with the
// expected diameter known, known 5% wrong, and not known; and what the middle of the bright area would give.
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <random>
#include <vector>
#include "MoonLimb.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}

constexpr int W = 200, H = 160;

// Renders the Moon; returns the frame. k: lit fraction; theta: direction of the bright limb in the image (rad,
// from +x towards +y); R: radius (px).
static bool flatShading = false;  // lit parts evenly bright (no bright limb), to separate shading from method
static std::vector<uint8_t> render(double cx, double cy, double R, double k, double theta, std::mt19937& rng) {
  const double i = acos(2 * k - 1);  // phase angle
  const double sx = sin(i) * cos(theta), sy = sin(i) * sin(theta), sz = cos(i);
  // Maria: dark patches fixed on the disc (in disc coordinates, units of R).
  const double mar[3][3] = {{-0.3, -0.25, 0.30}, {0.25, 0.1, 0.25}, {-0.05, 0.45, 0.22}};
  std::vector<double> f(W * H, 0.0);
  const int S = 4;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      if (fabs(x - cx) > R + 2 || fabs(y - cy) > R + 2) continue;
      double sum = 0;
      for (int a = 0; a < S; a++)
        for (int b = 0; b < S; b++) {
          const double px = x - 0.5 + (b + 0.5) / S, py = y - 0.5 + (a + 0.5) / S;  // pixel centre at integer coords
          const double u = (px - cx) / R, v = (py - cy) / R, rr = u * u + v * v;
          if (rr >= 1) continue;
          const double nz = sqrt(1 - rr);
          const double mu0 = u * sx + v * sy + nz * sz;
          double albedo = 1.0;
          for (auto& m : mar)
            if ((u - m[0]) * (u - m[0]) + (v - m[1]) * (v - m[1]) < m[2] * m[2]) albedo = 0.62;
          double val = 0.004 * albedo;  // earthshine
          if (mu0 > 0) val += albedo * (flatShading ? 0.5 : mu0 / (mu0 + nz));
          sum += val;
        }
      f[y * W + x] = sum / (S * S);
    }
  // Blur (Gaussian, sigma 0.9 px).
  const double sig = 0.9;
  double ker[7], ks = 0;
  for (int t = -3; t <= 3; t++) ks += ker[t + 3] = exp(-t * t / (2 * sig * sig));
  for (double& kv : ker) kv /= ks;
  std::vector<double> g(W * H, 0.0), o(W * H, 0.0);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      double s = 0;
      for (int t = -3; t <= 3; t++) s += ker[t + 3] * f[y * W + std::min(W - 1, std::max(0, x + t))];
      g[y * W + x] = s;
    }
  double mx = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      double s = 0;
      for (int t = -3; t <= 3; t++) s += ker[t + 3] * g[std::min(H - 1, std::max(0, y + t)) * W + x];
      o[y * W + x] = s;
      if (s > mx) mx = s;
    }
  std::normal_distribution<double> noise(0, 2.0);
  std::vector<uint8_t> img(W * H);
  for (int p = 0; p < W * H; p++) {
    const double v = 12 + 190 * o[p] / mx + noise(rng);
    img[p] = (uint8_t)std::max(0.0, std::min(255.0, round(v)));
  }
  return img;
}

struct Stats { double worst = 0, ss = 0; int n = 0, misses = 0; void add(double e) { worst = std::max(worst, e); ss += e * e; n++; } };
const double FRACS[] = {0.05, 0.10, 0.15, 0.25, 0.40, 0.50, 0.65, 0.80, 0.90, 0.97, 1.00};
constexpr int NF = sizeof FRACS / sizeof FRACS[0];

// One shading: 36 frames per lit fraction (12 angles x 3), the table, and the worst errors (diameter known).
static void runShading(bool flat, bool verbose, Stats* known) {
  flatShading = flat;
  std::mt19937 rng(20261213);
  std::uniform_real_distribution<double> uni(0, 1);
  Stats off5[NF], unknown[NF], lit[NF];
  int held[NF] = {0};
  double worstRadius = 0;
  printf("\n      %s shading\n", flat ? "Flat (lit parts evenly bright)" : "Lommel-Seeliger (as the Moon: bright lit limb)");
  printf("      lit   | expected diameter known | known 5%% wrong | not known      | bright-area middle\n");
  printf("      frac  | worst   rms   held      | worst   rms    | worst   rms    | worst\n");
  for (int f = 0; f < NF; f++) {
    for (int a = 0; a < 12; a++)
      for (int rep = 0; rep < 3; rep++) {
        const double theta = (a * 30 + uni(rng) * 4 - 2) * M_PI / 180;
        const double R = 15.5 + 2 * uni(rng);
        const double cx = 70 + 60 * uni(rng), cy = 55 + 50 * uni(rng);
        const std::vector<uint8_t> img = render(cx, cy, R, FRACS[f], theta, rng);
        const MoonLimbResult r1 = fitMoonLimb(img.data(), W, H, 2 * R);
        const MoonLimbResult r2 = fitMoonLimb(img.data(), W, H, 2 * R * (rep == 0 ? 1.05 : rep == 1 ? 0.95 : 1.03));
        const MoonLimbResult r3 = fitMoonLimb(img.data(), W, H, 0);
        if (r1.found) {
          known[f].add(hypot(r1.x - cx, r1.y - cy));
          lit[f].add(hypot(r1.litX - cx, r1.litY - cy));
          worstRadius = std::max(worstRadius, fabs(r1.r - R));
          held[f] += r1.radiusHeld;
        } else known[f].misses++;
        if (r2.found) off5[f].add(hypot(r2.x - cx, r2.y - cy)); else off5[f].misses++;
        if (r3.found) unknown[f].add(hypot(r3.x - cx, r3.y - cy)); else unknown[f].misses++;
        if (verbose)
          printf("        k %.2f th %3.0f R %.2f: err %.2f (r %.2f, %d/%d pts, rms %.2f%s) | 5%% %.2f | free %.2f %s\n",
                 FRACS[f], theta * 180 / M_PI, R, hypot(r1.x - cx, r1.y - cy), r1.r, r1.limbPoints, r1.edgePoints,
                 r1.rmsPx, r1.radiusHeld ? " held" : "", hypot(r2.x - cx, r2.y - cy), hypot(r3.x - cx, r3.y - cy),
                 r1.found ? "" : r1.reason);
      }
    auto rms = [](const Stats& s) { return sqrt(s.ss / std::max(1, s.n)); };
    printf("      %.2f  | %5.2f %5.2f  %2d/36     | %5.2f %5.2f   | %5.2f %5.2f%s| %5.1f\n", FRACS[f], known[f].worst,
           rms(known[f]), held[f], off5[f].worst, rms(off5[f]), unknown[f].worst, rms(unknown[f]),
           (unknown[f].misses || off5[f].misses) ? " (miss)" : "       ", lit[f].worst);
  }
  printf("      worst radius error with the diameter known: %.2f px\n", worstRadius);
}

static double worstOver(const Stats* s, double lo, double hi) {
  double w = 0;
  for (int f = 0; f < NF; f++)
    if (FRACS[f] >= lo && FRACS[f] <= hi) w = std::max(w, s[f].worst);
  return w;
}
static int missesOf(const Stats* s) {
  int m = 0;
  for (int f = 0; f < NF; f++) m += s[f].misses;
  return m;
}

int main(int argc, char** argv) {
  bool verbose = false;
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "-v")) verbose = true;
  Stats ls[NF], flat[NF];
  runShading(false, verbose, ls);
  runShading(true, verbose, flat);
  printf("\n");
  // Limits set from the results on 13 Dec 2026, so a change that makes the fit worse shows up. 1 px = about 1'.
  check(missesOf(ls) == 0 && missesOf(flat) == 0, "found in every frame (diameter known)");
  check(worstOver(ls, 0.40, 0.90) < 0.45, "Moon-like shading, 40-90% lit: centre within 0.45 px");
  check(worstOver(ls, 0.25, 1.00) < 0.90, "Moon-like shading, 25-100% lit: centre within 0.9 px");
  check(worstOver(ls, 0.00, 1.00) < 1.00, "Moon-like shading, every phase from 5% lit: centre within 1 px");
  check(worstOver(flat, 0.25, 0.90) < 0.30, "flat shading, 25-90% lit: centre within 0.3 px");
  check(worstOver(flat, 0.00, 1.00) < 1.50, "flat shading, every phase from 5% lit: centre within 1.5 px");
  check(worstOver(ls, 1.0, 1.0) < 0.1 && worstOver(flat, 1.0, 1.0) < 0.1, "full Moon: centre within 0.1 px");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
