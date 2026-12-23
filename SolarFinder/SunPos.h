#pragma once
// The sun's position for PC mode's Find, plus parsing the mount's UTC time.
// Plain C++ (no Arduino), so tools/test_sunpos.cpp can test it on the Mac.
//
// Low-precision solar coordinates from the Astronomical Almanac: about 0.01 deg from 1950 to 2050,
// far better than the finder needs (its field is 13 x 10 deg).

#include <math.h>
#include <stdlib.h>

struct SunPos {
  double raHours = 0;  // right ascension, 0..24
  double decDeg = 0;
  double altDeg = 0;   // altitude above the horizon (no refraction)
};

// Unix seconds (UTC) to Julian Date.
inline double sunJulianDate(double unixSec) { return unixSec / 86400.0 + 2440587.5; }

// j2000: true for J2000 coordinates (the mount driver's EquatorialSystem is 2), false for
// coordinates of date (JNow, what most mounts use). latDeg north +, lonDeg east +.
inline SunPos sunPosition(double unixSec, double latDeg, double lonDeg, bool j2000) {
  const double D2R = M_PI / 180.0;
  const double n = sunJulianDate(unixSec) - 2451545.0;          // days since J2000.0
  const double L = fmod(280.460 + 0.9856474 * n, 360.0);         // mean longitude, equinox of date
  const double g = fmod(357.528 + 0.9856003 * n, 360.0) * D2R;   // mean anomaly
  const double lambda = L + 1.915 * sin(g) + 0.020 * sin(2 * g); // ecliptic longitude, equinox of date
  const double eps = 23.439 - 0.0000004 * n;                     // obliquity of date

  // Coordinates of date, then the altitude from the hour angle (sidereal time + longitude - RA).
  double lr = lambda * D2R, er = eps * D2R;
  const double raDate = atan2(cos(er) * sin(lr), cos(lr));
  const double decDate = asin(sin(er) * sin(lr));
  const double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0) * D2R;
  const double ha = gmst + lonDeg * D2R - raDate;
  const double lat = latDeg * D2R;

  SunPos p;
  p.altDeg = asin(sin(lat) * sin(decDate) + cos(lat) * cos(decDate) * cos(ha)) / D2R;
  double ra = raDate, dec = decDate;
  if (j2000) {
    // Back to the J2000 equinox: remove the general precession in longitude since 2000.
    lr = (lambda - 1.3970 * n / 36525.0) * D2R;
    er = 23.4393 * D2R;
    ra = atan2(cos(er) * sin(lr), cos(lr));
    dec = asin(sin(er) * sin(lr));
  }
  ra /= D2R;
  if (ra < 0) ra += 360.0;
  p.raHours = ra / 15.0;
  p.decDeg = dec / D2R;
  return p;
}

// Altitude (deg, no refraction) of a point given in the mount's coordinates. The J2000 / of-date difference (well
// under 1 deg) doesn't matter for keeping the search above the horizon.
inline double altitudeOf(double raHours, double decDeg, double unixSec, double latDeg, double lonDeg) {
  const double D2R = M_PI / 180.0;
  const double n = sunJulianDate(unixSec) - 2451545.0;
  const double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0) * D2R;
  const double ha = gmst + lonDeg * D2R - raHours * 15.0 * D2R, lat = latDeg * D2R, dec = decDeg * D2R;
  return asin(sin(lat) * sin(dec) + cos(lat) * cos(dec) * cos(ha)) / D2R;
}

// Parallactic angle (deg) of a point: how far the direction to the zenith is turned from north, towards east
// (positive west of the meridian). On an alt-az mount the camera turns against RA and Dec by this angle, so a
// calibration made at one angle is turned by the change (field rotation).
inline double parallacticDeg(double raHours, double decDeg, double unixSec, double latDeg, double lonDeg) {
  const double D2R = M_PI / 180.0;
  const double n = sunJulianDate(unixSec) - 2451545.0;
  const double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0) * D2R;
  const double ha = gmst + lonDeg * D2R - raHours * 15.0 * D2R, lat = latDeg * D2R, dec = decDeg * D2R;
  return atan2(sin(ha), tan(lat) * cos(dec) - sin(dec) * cos(ha)) / D2R;
}

// Days from 1970-01-01 to a civil date (Howard Hinnant's algorithm).
inline long sunDaysFromCivil(long y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

// Parses an ISO 8601 UTC time as Alpaca's UTCDate gives it, e.g. "2026-12-01T13:45:12.1234567Z"
// (the Z and the fraction are optional). Returns unix seconds, or -1 if it can't be read.
inline double sunParseIsoUtc(const char* s) {
  if (!s) return -1;
  char* e;
  const long y = strtol(s, &e, 10);
  if (*e != '-') return -1;
  const long mo = strtol(e + 1, &e, 10);
  if (*e != '-') return -1;
  const long d = strtol(e + 1, &e, 10);
  if (*e != 'T' && *e != ' ') return -1;
  const long h = strtol(e + 1, &e, 10);
  if (*e != ':') return -1;
  const long mi = strtol(e + 1, &e, 10);
  if (*e != ':') return -1;
  const double sec = strtod(e + 1, &e);
  if (y < 2000 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec >= 61) return -1;
  return sunDaysFromCivil(y, (unsigned)mo, (unsigned)d) * 86400.0 + h * 3600.0 + mi * 60.0 + sec;
}
