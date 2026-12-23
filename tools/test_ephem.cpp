// Tests for the Moon and planet positions (SolarFinder/MoonPos.h, PlanetPos.h), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_ephem.cpp -o /tmp/test_ephem && /tmp/test_ephem [ephem_ref.csv]
// 1. Textbook checks: Meeus's worked examples (Moon 47.a, Venus 32.a and 33.a), exact to the printed digits.
// 2. With a reference file (tools/make_ephem_ref.py writes it from a JPL ephemeris with skyfield): the error at every
//    line, both apparent of date (JNow) and J2000 (astrometric), seen from the place in the line; the worst per body.
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "MoonPos.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}
// Unix seconds (UT, using the same delta T as the headers) for a Julian Date in TT, as the textbook gives it.
static double unixFromJdTT(double jd) { return (jd - 2440587.5) * 86400.0 - ephem::deltaT(0); }
// Angle between two RA/Dec positions, arcsec.
static double sepArcsec(double ra1h, double d1, double ra2h, double d2) {
  const double D = M_PI / 180;
  const double a1 = ra1h * 15 * D, a2 = ra2h * 15 * D, b1 = d1 * D, b2 = d2 * D;
  const double x = cos(b1) * sin(a1 - a2), y = cos(b2) * sin(b1) - sin(b2) * cos(b1) * cos(a1 - a2);
  const double z = sin(b2) * sin(b1) + cos(b2) * cos(b1) * cos(a1 - a2);
  return atan2(sqrt(x * x + y * y), z) / D * 3600;
}

static void textbook() {
  using namespace ephem;
  // Moon, Meeus example 47.a: 1992 April 12, 0h TD.
  const double Tm = (2448724.5 - 2451545.0) / 36525.0;
  double lon, lat, dist;
  moonGeocentric(Tm, &lon, &lat, &dist);
  printf("      Moon 47.a: lambda %.6f beta %.6f dist %.1f km\n", lon / D2R, lat / D2R, dist);
  check(fabs(lon / D2R - 133.162655) < 2e-6 && fabs(lat / D2R + 3.229126) < 2e-6 && fabs(dist - 368409.7) < 0.2,
        "Moon 47.a: lambda 133.162655, beta -3.229126, 368409.7 km");
  BodyPos m = moonPosition(unixFromJdTT(2448724.5), 0, 0, false, true);
  const double em = sepArcsec(m.raHours, m.decDeg, 134.688470 / 15, 13.768368);
  printf("      Moon 47.a apparent: RA %.6f deg Dec %.6f deg (%.2f\" from the book)\n", m.raHours * 15, m.decDeg, em);
  check(em < 1.0, "Moon 47.a apparent RA 134.688470, Dec 13.768368 (within 1\")");

  // Venus, Meeus example 32.a: 1992 December 20, 0h TD (VSOP87D sums, before the FK5 correction).
  const double tau = (2448976.5 - 2451545.0) / 365250.0;
  const double L = vsopSum(vsop::VENUS.L, vsop::VENUS.nL, tau), B = vsopSum(vsop::VENUS.B, vsop::VENUS.nB, tau),
               R = vsopSum(vsop::VENUS.R, vsop::VENUS.nR, tau);
  printf("      Venus 32.a: L %.5f B %.5f R %.6f\n", norm360(L / D2R), B / D2R, R);
  check(fabs(norm360(L / D2R) - 26.11428) < 2e-5 && fabs(B / D2R + 2.62070) < 2e-5 && fabs(R - 0.724603) < 2e-6,
        "Venus 32.a: L 26.11428, B -2.62070, R 0.724603");
  // ... and its apparent place, Meeus example 33.a: RA 21h04m41.454s, Dec -18 53' 16.84".
  BodyPos v = planetPosition(PLANET_VENUS, unixFromJdTT(2448976.5), 0, 0, false, true);
  const double ev = sepArcsec(v.raHours, v.decDeg, (21 + 4 / 60.0 + 41.454 / 3600) , -(18 + 53 / 60.0 + 16.84 / 3600));
  printf("      Venus 33.a apparent: RA %.6f h Dec %.6f deg (%.2f\" from the book)\n", v.raHours, v.decDeg, ev);
  check(ev < 1.0, "Venus 33.a apparent RA 21h04m41.454s, Dec -18 53' 16.84\" (within 1\")");
}

// Reference lines: body,unix,lat,lon,ra_app_h,dec_app_deg,ra_j2000_h,dec_j2000_deg
static void reference(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) { printf("      no reference file %s: skipped\n", path); return; }
  const char* names[] = {"moon", "venus", "mars", "jupiter", "saturn"};
  double worstApp[5] = {0}, worstJ2k[5] = {0}, sumApp[5] = {0}, sumJ2k[5] = {0};
  double whenApp[5] = {0}, whenJ2k[5] = {0};
  int count[5] = {0};
  char line[256];
  while (fgets(line, sizeof line, f)) {
    char body[16];
    double t, la, lo, ra, de, raJ, deJ;
    if (sscanf(line, "%15[^,],%lf,%lf,%lf,%lf,%lf,%lf,%lf", body, &t, &la, &lo, &ra, &de, &raJ, &deJ) != 8) continue;
    int b = -1;
    for (int i = 0; i < 5; i++)
      if (!strcmp(body, names[i])) b = i;
    if (b < 0) continue;
    BodyPos pa = b == 0 ? moonPosition(t, la, lo, false) : planetPosition((PlanetId)(b - 1), t, la, lo, false);
    BodyPos pj = b == 0 ? moonPosition(t, la, lo, true) : planetPosition((PlanetId)(b - 1), t, la, lo, true);
    const double ea = sepArcsec(pa.raHours, pa.decDeg, ra, de), ej = sepArcsec(pj.raHours, pj.decDeg, raJ, deJ);
    if (ea > worstApp[b]) { worstApp[b] = ea; whenApp[b] = t; }
    if (ej > worstJ2k[b]) { worstJ2k[b] = ej; whenJ2k[b] = t; }
    sumApp[b] += ea * ea;
    sumJ2k[b] += ej * ej;
    count[b]++;
  }
  fclose(f);
  printf("\n      Against %s (arcsec; 1 finder pixel is about 57\"):\n", path);
  printf("      %-8s %6s %10s %10s %10s %10s\n", "body", "lines", "JNow rms", "JNow max", "J2000 rms", "J2000 max");
  for (int b = 0; b < 5; b++) {
    if (!count[b]) continue;
    printf("      %-8s %6d %10.2f %10.2f %10.2f %10.2f   (worst at unix %.0f / %.0f)\n", names[b], count[b],
           sqrt(sumApp[b] / count[b]), worstApp[b], sqrt(sumJ2k[b] / count[b]), worstJ2k[b], whenApp[b], whenJ2k[b]);
    // Limits from the results on 13 Dec 2026 (DE421, 2026-2040): Moon 26.6" (the shortened lunar theory's own
    // error), planets 1.5-4.7". Half a pixel is about 28".
    const double lim = b == 0 ? 30 : 10;
    char what[96];
    snprintf(what, sizeof what, "%s: worst error under %.0f\"", names[b], lim);
    check(worstApp[b] < lim && worstJ2k[b] < lim, what);
  }
}

int main(int argc, char** argv) {
  textbook();
  reference(argc > 1 ? argv[1] : "ephem_ref.csv");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
