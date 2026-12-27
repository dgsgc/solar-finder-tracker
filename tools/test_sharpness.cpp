// Tests for the Focus check's number (SolarFinder/Sharpness.h), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_sharpness.cpp -o /tmp/test_sharpness && /tmp/test_sharpness
#include <math.h>
#include <stdio.h>
#include <vector>
#include "Sharpness.h"
static int fails = 0;
static void check(bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
// A disc of this brightness on a dark sky with a little noise, its edge blurred over `blur` pixels.
static std::vector<uint8_t> disc(int w, int h, float cx, float cy, float d, float blur, int level) {
  std::vector<uint8_t> f(w * h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) f[y * w + x] = (uint8_t)(level / (1 + exp((hypot(x - cx, y - cy) - d / 2) / blur)) + (x * 7 + y * 13) % 4);
  return f;
}
int main() {
  const struct { int w, h; float d; const char* what; } sizes[] = {{800, 600, 34, "the Moon in the big picture"}, {320, 240, 13, "the Moon in the small picture"}};
  for (const auto& z : sizes) {
    int last = 0, whole[2] = {};
    bool rises = true;
    for (const float b : {4.0f, 3.0f, 2.2f, 1.6f, 1.1f, 0.7f}) {
      const auto f = disc(z.w, z.h, z.w / 2 + 3.3f, z.h / 2 - 20.6f, z.d, b, 220);
      const int s = sharpDisc(f.data(), z.w, z.h, z.w / 2 + 3.3f, z.h / 2 - 20.6f, z.d);
      whole[b < 1] = sharpFrame(f.data(), z.w, z.h);
      printf("      blur %.1f px: %d (whole picture %d)\n", b, s, whole[b < 1]);
      if (s <= last) rises = false;
      last = s;
    }
    check(rises, z.what);
  }
  const auto e = disc(800, 600, 4, 4, 34, 1, 220);
  check(sharpDisc(e.data(), 800, 600, 4, 4, 34) > 0 && sharpDisc(e.data(), 800, 600, 799, 599, 34) >= 0, "at the picture's edge, and in its corner");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails != 0;
}
