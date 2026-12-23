// Tests the Sun detector (SolarFinder/SunDetect.cpp) on the Mac with drawn pictures, or with real ones (.pgm, 800x600):
//   c++ -std=c++17 -Isim/stubs sun_detect_check.cpp ../SolarFinder/SunDetect.cpp -o /tmp/sdc && /tmp/sdc [picture.pgm ...]
#include <math.h>
#include <stdio.h>
#include <vector>
#include "../SolarFinder/SunDetect.h"
static const int W = 800, H = 600;
static std::vector<uint8_t> img(W * H);
// A disc with a soft edge (blur px), or with r = 0 a glow fading over `blur` px.
static SunResult draw(double cx, double cy, double r, double blur, double level) {
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    const double d = hypot(x - cx, y - cy);
    const double v = r > 0 ? level / (1 + exp((d - r) / blur)) : level * exp(-d * d / (2 * blur * blur));
    img[y * W + x] = (uint8_t)fmin(255, 4 + v);
  }
  return detectSun(img.data(), W, H, 33.9f);
}
static int bad = 0;
static void want(const char* what, const SunResult& r, bool found) {
  if (r.found != found || r.covered) bad++;
  printf("%s %s: found=%d partial=%d d=%.1f %s\n", (r.found == found && !r.covered) ? "PASS" : "FAIL", what, r.found, r.partial, r.diamPx, r.reason);
}
int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb"); int w, h, m;
    if (!f || fscanf(f, "P5 %d %d %d", &w, &h, &m) != 3 || w != W || h != H) { printf("can't read %s\n", argv[i]); return 1; }
    fgetc(f); if (fread(img.data(), 1, W * H, f) != (size_t)W * H) return 1; fclose(f);
    const SunResult r = detectSun(img.data(), W, H, 33.9f);
    printf("%s: found=%d partial=%d x=%.1f y=%.1f d=%.1f peak=%d bg=%d %s\n", argv[i], r.found, r.partial, r.x, r.y, r.diamPx, r.peak, r.bg, r.reason);
    if (r.covered) printf("   covered, centre %s\n", r.sure ? "from the edge" : "unknown");
  }
  for (double lv : {90.0, 200.0, 900.0}) {
    want("whole disc", draw(400, 300, 17, 1, lv), true);
    want("disc, a little soft", draw(400, 300, 17, 2.5, lv), true);
    want("half disc at the edge", draw(799, 300, 17, 1, lv), true);
    want("most of a disc at the edge", draw(790, 300, 17, 1.5, lv), true);
    want("disc in the corner", draw(790, 590, 17, 1, lv), true);
  }
  // A dark bar (a branch) across the disc: flagged, and the centre right to 1.2 px (24") whenever it says it's sure.
  int sure = 0, cov = 0, tries = 0;
  double worst = 0, plain = 0;
  for (double lv : {200.0, 900.0}) for (int wd : {3, 6, 10, 16}) for (int off = -16; off <= 16; off += 4) for (int deg = 0; deg < 180; deg += 30) {
    const double cx = 400.3, cy = 300.6, a = deg * M_PI / 180;
    draw(cx, cy, 17, 1, lv);
    double sx = 0, sy = 0, n = 0;
    for (int y = 280; y < 322; y++) for (int x = 380; x < 422; x++) {
      if (fabs((x - cx) * cos(a) + (y - cy) * sin(a) - off) < wd / 2.0) img[y * W + x] = 6;
      if (img[y * W + x] > 104) { sx += x; sy += y; n++; }
    }
    const SunResult r = detectSun(img.data(), W, H, 33.9f);
    tries++;
    const double light = n ? hypot(sx / n - cx, sy / n - cy) : 99;
    if (r.covered) cov++;
    if (r.found && !r.covered && light > 1.2) { bad++; printf("FAIL bar %d px at %d, %d deg: not noticed, centre %.1f px off\n", wd, off, deg, light); }
    if (r.covered && r.sure) { sure++; const double e = hypot(r.x - cx, r.y - cy); worst = fmax(worst, e); plain = fmax(plain, light);
      if (e > 1.2) { bad++; printf("FAIL bar %d px at %d, %d deg: centre %.1f px off\n", wd, off, deg, e); } }
  }
  printf("branches: %d drawn, %d noticed, %d with the centre from the edge (worst %.2f px; the old way %.1f px)\n", tries, cov, sure, worst, plain);
  want("glow at the edge", draw(799, 340, 0, 18, 200), false);
  want("wide glow from outside the view", draw(830, 340, 0, 40, 300), false);
  printf(bad ? "%d failed\n" : "Sun detector: all passed\n", bad);
  return bad != 0;
}
