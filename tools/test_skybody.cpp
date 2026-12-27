// Tests for SolarFinder/SkyBody.h (what the finder points at, and the night rule), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_skybody.cpp -o /tmp/test_skybody && /tmp/test_skybody
#include <stdio.h>
#include <math.h>
#include "SkyBody.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}

int main() {
  const double LAT = 51.48, LON = -0.0;
  char why[160];

  // Names and rates.
  SkyBody b;
  check(skyBodyFromName("moon", &b) && b == SkyBody::MOON && skyBodyFromName("JUPITER", &b) && b == SkyBody::JUPITER &&
            !skyBodyFromName("pluto", &b),
        "names read in any case; unknown ones refused");
  check(skyBodyAlpacaRate(SkyBody::SUN) == 2 && skyBodyAlpacaRate(SkyBody::MOON) == 1 && skyBodyAlpacaRate(SkyBody::MARS) == 0 &&
            !strcmp(skyBodyAirRate(SkyBody::MOON), "Lunar") && !strcmp(skyBodyAirRate(SkyBody::SUN), "Solar"),
        "tracking rates: Solar 2, Lunar 1, Sidereal 0");

  // The Sun goes through unchanged: the same numbers as sunPosition.
  const double t = sunParseIsoUtc("2027-06-21T12:00:00Z");
  const SunPos s = sunPosition(t, LAT, LON, false);
  const SkyBodyPos ps = skyBodyPosition(SkyBody::SUN, t, LAT, LON, false);
  check(ps.raHours == s.raHours && ps.decDeg == s.decDeg && ps.altDeg == s.altDeg &&
            nightRefusal(SkyBody::SUN, ps, false, why, sizeof why) == nullptr,
        "the Sun: same position as sunPosition, no night rule");

  // The Moon and planets: the same as MoonPos/PlanetPos.
  const BodyPos m = moonPosition(t, LAT, LON, true);
  const SkyBodyPos pm = skyBodyPosition(SkyBody::MOON, t, LAT, LON, true);
  const BodyPos j = planetPosition(PLANET_SATURN, t, LAT, LON, false);
  const SkyBodyPos pj = skyBodyPosition(SkyBody::SATURN, t, LAT, LON, false);
  check(pm.raHours == m.raHours && pm.sunSepDeg == m.sunSepDeg && pj.decDeg == j.decDeg && pj.diamArcsec == j.diamArcsec,
        "Moon and Saturn: same as MoonPos / PlanetPos");

  // The night rule, on made-up positions.
  SkyBodyPos p;
  p.altDeg = 40; p.sunSepDeg = 90; p.sunAltDeg = -20;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) == nullptr, "Moon high, Sun far, night moves on: allowed");
  check(nightRefusal(SkyBody::MOON, p, false, why, sizeof why) && strstr(why, "Night moves are off"), "night moves off: refused");
  printf("      \"%s\"\n", why);
  p.sunSepDeg = 19.6;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) && strstr(why, "from the Sun"), "19.6 deg from the Sun: refused");
  printf("      \"%s\"\n", why);
  p.sunSepDeg = 20.0;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) == nullptr, "20 deg from the Sun: allowed");
  p.altDeg = 8;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) && strstr(why, "too low"), "Moon 8 deg up: refused");
  p.altDeg = 40; p.sunSepDeg = 60; p.sunAltDeg = 10;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) && strstr(why, "Sun has set"), "Moon by day, 60 deg from the Sun: refused");
  p.sunAltDeg = -0.5;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) != nullptr, "Moon, the Sun's top edge still up: refused");
  p.sunAltDeg = -1;
  check(nightRefusal(SkyBody::MOON, p, true, why, sizeof why) == nullptr, "Moon just after sunset: allowed");
  p.sunAltDeg = 10;
  check(nightRefusal(SkyBody::JUPITER, p, true, why, sizeof why) && strstr(why, "Too light"), "Jupiter by day: refused");
  printf("      \"%s\"\n", why);
  p.sunAltDeg = -7;
  check(nightRefusal(SkyBody::JUPITER, p, true, why, sizeof why) == nullptr, "Jupiter, Sun 7 deg down: allowed");

  // Real sky: a new Moon is always refused (it sits by the Sun), whatever the time.
  int newMoonRefused = 0, n = 0;
  const double nm = sunParseIsoUtc("2027-02-06T15:56:00Z");  // a new Moon
  for (double u = nm - 6 * 3600; u <= nm + 6 * 3600; u += 1800, n++) {
    const SkyBodyPos q = skyBodyPosition(SkyBody::MOON, u, LAT, LON, false);
    if (nightRefusal(SkyBody::MOON, q, true, why, sizeof why)) newMoonRefused++;
  }
  check(newMoonRefused == n, "within 6 h of a new Moon: always refused");

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
