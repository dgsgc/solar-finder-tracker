// Tests for the bright-star places (SolarFinder/StarPos.h, BrightStars.h), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_stars.cpp -o /tmp/test_stars && /tmp/test_stars [star_ref.csv]
// The reference (star_ref.csv) is from skyfield with JPL DE421 (make_star_ref.py), for the same catalogue values.
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "StarPos.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}

static double sepArcsec(double ra1, double d1, double ra2, double d2) {
  const double D = M_PI / 180;
  const double a = (ra1 - ra2) * 15 * D, x = cos(d2 * D) * sin(a);
  const double y = cos(d1 * D) * sin(d2 * D) - sin(d1 * D) * cos(d2 * D) * cos(a);
  return atan2(hypot(x, y), sin(d1 * D) * sin(d2 * D) + cos(d1 * D) * cos(d2 * D) * cos(a)) / D * 3600;
}

static int findHr(int hr) {
  for (int i = 0; i < BRIGHT_STAR_COUNT; i++)
    if (BRIGHT_STARS[i].hr == hr) return i;
  return -1;
}

int main(int argc, char** argv) {
  const char* ref = argc > 1 ? argv[1] : "star_ref.csv";

  // 1. The table itself.
  printf("      %d stars to V 4.5\n", BRIGHT_STAR_COUNT);
  bool sorted = true;
  for (int i = 1; i < BRIGHT_STAR_COUNT; i++) sorted &= BRIGHT_STARS[i].raDeg >= BRIGHT_STARS[i - 1].raDeg;
  check(BRIGHT_STAR_COUNT > 850 && BRIGHT_STAR_COUNT < 950 && sorted, "about 900 stars, sorted by RA");
  const int sirius = findHr(2491), polaris = findHr(424), vega = findHr(7001);
  check(sirius >= 0 && polaris >= 0 && vega >= 0 && BRIGHT_STARS[sirius].vmag == -146, "Sirius, Polaris, Vega there");

  // 2. Against skyfield.
  FILE* f = fopen(ref, "r");
  if (!f) { printf("FAIL  no %s\n", ref); return 1; }
  char line[256];
  fgets(line, sizeof line, f);
  double worstJ = 0, worstA = 0, ssA = 0;
  int n = 0, worstIdx = -1;
  while (fgets(line, sizeof line, f)) {
    int idx;
    double t, r2, d2, ra, da;
    if (sscanf(line, "%d,%lf,%lf,%lf,%lf,%lf", &idx, &t, &r2, &d2, &ra, &da) != 6) continue;
    double r, d;
    starPosition(idx, t, true, &r, &d);
    worstJ = fmax(worstJ, sepArcsec(r, d, r2, d2));
    starPosition(idx, t, false, &r, &d);
    const double e = sepArcsec(r, d, ra, da);
    if (e > worstA) { worstA = e; worstIdx = idx; }
    ssA += e * e;
    n++;
  }
  fclose(f);
  printf("      %d places 2026-2040: J2000 worst %.2f\", apparent worst %.2f\" (HR %d), rms %.2f\"\n", n, worstJ, worstA,
         worstIdx >= 0 ? BRIGHT_STARS[worstIdx].hr : 0, sqrt(ssA / fmax(1, n)));
  check(n > 3000, "reference read");
  check(worstJ < 1.0, "J2000 places within 1\" of skyfield");
  check(worstA < 2.0, "apparent places within 2\" of skyfield (the finder's pixel is about 60\")");

  // 3. starsNear: the right stars, nearest first, the same as checking every star.
  const double t = 1830000000.0;  // 2027-12
  StarNear out[64];
  double ra, dec;
  starPosition(findHr(1903), t, false, &ra, &dec);  // Alnilam, the belt's middle
  const int k = starsNear(ra, dec, 10.0, t, false, 4.5f, out, 64);
  bool order = true, betel = false, rigel = false;
  for (int i = 0; i < k; i++) {
    if (i) order &= out[i].sepDeg >= out[i - 1].sepDeg;
    betel |= BRIGHT_STARS[out[i].index].hr == 2061;
    rigel |= BRIGHT_STARS[out[i].index].hr == 1713;
  }
  int brute = 0;
  for (int i = 0; i < BRIGHT_STAR_COUNT; i++) {
    double r, d;
    starPosition(i, t, false, &r, &d);
    if (sepArcsec(r, d, ra, dec) <= 10.0 * 3600) brute++;
  }
  printf("      within 10 deg of Alnilam: %d stars (checking every star: %d); nearest %.3f deg, V %.2f\n", k, brute,
         out[0].sepDeg, out[0].vmag);
  check(k == brute && order && betel && rigel && out[0].sepDeg < 1e-4, "Orion: same count as checking every star, "
        "nearest first, Betelgeuse and Rigel in, Alnilam itself first");
  StarNear few[3];
  const int k3 = starsNear(ra, dec, 10.0, t, false, 4.5f, few, 3);
  check(k3 == 3 && few[0].index == out[0].index && few[1].index == out[1].index && few[2].index == out[2].index,
        "a short list keeps the three nearest");
  const int kp = starsNear(0, 90, 3.0, t, true, 2.5f, out, 64);
  check(kp == 1 && out[0].index == polaris, "J2000, 3 deg round the pole, to V 2.5: Polaris only");
  const int ka = starsNear(0, 0, 180.0, t, true, 9.0f, out, 64);
  check(ka == 64, "the whole sky fills the list");

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
