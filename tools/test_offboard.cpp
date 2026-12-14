// Tests for the plain C++ parts of PC mode, run on the Mac:
//   c++ -std=c++17 -I ../SolarFinder test_offboard.cpp -o /tmp/test_offboard && /tmp/test_offboard
// Checks the sun's position at the 2026 equinox and December solstice, the noon altitude in London,
// the ISO time parser, and reading Alpaca replies.
#include <stdio.h>
#include <math.h>
#include "SunPos.h"
#include "AlpacaParse.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}
static bool near(double a, double b, double tol) { return fabs(a - b) <= tol; }

int main() {
  // Time parsing
  const double eq = sunParseIsoUtc("2026-03-20T14:46:00Z");  // March equinox 2026, 14:46 UTC
  check(near(eq, 1774017960, 0.5), "ISO time: 2026-03-20T14:46:00Z");
  check(near(sunParseIsoUtc("2026-12-01T13:45:12.5"), 1796132712.5, 0.01), "ISO time: fraction, no Z");
  check(sunParseIsoUtc("garbage") < 0, "ISO time: rejects garbage");

  // March equinox: the sun crosses RA 0h, Dec 0 (of date).
  SunPos p = sunPosition(eq, 51.5, 0, false);
  const double ra = p.raHours > 12 ? p.raHours - 24 : p.raHours;
  printf("      equinox: RA %.4f h, Dec %.4f deg\n", p.raHours, p.decDeg);
  check(near(ra, 0, 0.01) && near(p.decDeg, 0, 0.02), "equinox: RA 0h Dec 0 (within 0.15 / 0.02 deg)");

  // December solstice 2026, 21 Dec 20:50 UTC: RA 18h, Dec -23.44 (of date).
  const double sol = sunParseIsoUtc("2026-12-21T20:50:00Z");
  p = sunPosition(sol, 51.5, 0, false);
  printf("      solstice: RA %.4f h, Dec %.4f deg\n", p.raHours, p.decDeg);
  check(near(p.raHours, 18, 0.01) && near(p.decDeg, -23.44, 0.01), "solstice: RA 18h Dec -23.44");

  // J2000 coordinates are offset by ~26.9 years of precession: RA about 1.6 min less at the solstice.
  SunPos j = sunPosition(sol, 51.5, 0, true);
  printf("      solstice J2000: RA %.4f h, Dec %.4f deg\n", j.raHours, j.decDeg);
  check(near((p.raHours - j.raHours) * 60, 1.68, 0.2) && near(j.decDeg, -23.44, 0.01), "solstice J2000: RA ~1.7 min less");

  // Noon altitude in London on 21 Dec: 90 - 51.5 - 23.44 = 15.06 deg, at about 11:58 UTC.
  p = sunPosition(sunParseIsoUtc("2026-12-21T11:58:00Z"), 51.5, 0, false);
  printf("      London noon altitude: %.3f deg\n", p.altDeg);
  check(near(p.altDeg, 15.06, 0.05), "London noon altitude 21 Dec ~15.06 deg");
  // ... and below the horizon at midnight; west longitude moves noon later.
  check(sunPosition(sunParseIsoUtc("2026-12-21T00:00:00Z"), 51.5, 0, false).altDeg < -50, "London midnight: below horizon");
  p = sunPosition(sunParseIsoUtc("2026-12-21T16:58:00Z"), 51.5, -75, false);
  check(near(p.altDeg, 15.06, 0.1), "75 deg W: noon 5 h later");

  // Alpaca replies
  const char* r1 = "{\"Value\":12.25,\"ClientTransactionID\":3,\"ServerTransactionID\":9,\"ErrorNumber\":0,\"ErrorMessage\":\"\"}";
  double d = 0;
  char msg[64];
  check(apNumber(r1, "Value", &d) && d == 12.25 && apError(r1, msg, sizeof msg) == 0, "number value, no error");
  const char* r2 = "{ \"Value\" : true , \"ErrorNumber\":0}";
  bool b = false;
  check(apBool(r2, "value", &b) && b, "bool value, spaces, key case");
  const char* r3 = "{\"Value\":null,\"ErrorNumber\":1024,\"ErrorMessage\":\"Property SideOfPier is not implemented\"}";
  check(apError(r3, msg, sizeof msg) == 1024 && !strcmp(msg, "Property SideOfPier is not implemented"), "error number and message");
  check(apError("<html>404</html>", msg, sizeof msg) == -1, "non-JSON reply is an error");
  const char* r4 = "{\"Value\":\"2026-12-01T13:45:12.1234567Z\",\"ErrorNumber\":0}";
  char t[40];
  check(apString(r4, "Value", t, sizeof t) && near(sunParseIsoUtc(t), 1796132712.1234567, 0.001), "UTCDate string");
  check(apArrayHas("{\"Value\":[0,1,2,3],\"ErrorNumber\":0}", 2), "TrackingRates has solar (2)");
  check(!apArrayHas("{\"Value\":[0, 1],\"ErrorNumber\":0}", 2), "TrackingRates without solar");
  const char* disc = "{\"AlpacaPort\":32323}";
  check(apNumber(disc, "AlpacaPort", &d) && d == 32323, "discovery reply");
  const char* devs = "{\"Value\":[{\"DeviceName\":\"Focuser\",\"DeviceType\":\"Focuser\",\"DeviceNumber\":0,\"UniqueID\":\"a\"},"
                     "{\"DeviceName\":\"ZWO AM3\",\"DeviceType\":\"Telescope\",\"DeviceNumber\":1,\"UniqueID\":\"b\"}],\"ErrorNumber\":0}";
  char name[40];
  check(apFirstDevice(devs, "Telescope", name, sizeof name) == 1 && !strcmp(name, "ZWO AM3"), "configured devices: telescope 1");
  check(apFirstDevice("{\"Value\":[],\"ErrorNumber\":0}", "Telescope", name, sizeof name) == -1, "no telescope listed");

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
