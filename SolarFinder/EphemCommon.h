#pragma once
// Shared pieces for the Moon and planet positions (MoonPos.h, PlanetPos.h): time scales, nutation, precession,
// sidereal time, the observer's place on the Earth and small vector helpers. Plain C++ (no Arduino), so the Mac
// tests (tools/test_ephem.cpp) build it as it is. Formulas from Meeus, "Astronomical Algorithms" (2nd ed.).
// Not used by the Sun mode (SunPos.h stays as it is).

#include <math.h>

namespace ephem {

constexpr double D2R = M_PI / 180.0;
constexpr double AS2R = D2R / 3600.0;        // arcseconds to radians
constexpr double AU_KM = 149597870.7;
constexpr double EARTH_RADIUS_KM = 6378.137;
constexpr double LIGHT_DAYS_PER_AU = 0.0057755183;
constexpr double C_AU_PER_DAY = 1.0 / LIGHT_DAYS_PER_AU;

// TT - UT1 in seconds. About 69.1 s in 2025 and nearly flat since 2017; predictions to 2040 differ by a few
// seconds, which moves the Moon by about 1.5" and the planets by far less.
inline double deltaT(double /*unixSec*/) { return 69.2; }

inline double julianDateUT(double unixSec) { return unixSec / 86400.0 + 2440587.5; }
// Julian centuries of TT from J2000.0.
inline double centuriesTT(double unixSec) {
  return (julianDateUT(unixSec) + deltaT(unixSec) / 86400.0 - 2451545.0) / 36525.0;
}

inline double norm360(double d) {
  d = fmod(d, 360.0);
  return d < 0 ? d + 360.0 : d;
}

struct Vec3 { double x = 0, y = 0, z = 0; };
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double length(Vec3 a) { return sqrt(dot(a, a)); }
// From spherical (longitude, latitude in radians, distance).
inline Vec3 fromSpherical(double lon, double lat, double r) {
  return {r * cos(lat) * cos(lon), r * cos(lat) * sin(lon), r * sin(lat)};
}

struct Mat3 { double m[3][3]; };
inline Vec3 operator*(const Mat3& a, Vec3 v) {
  return {a.m[0][0] * v.x + a.m[0][1] * v.y + a.m[0][2] * v.z,
          a.m[1][0] * v.x + a.m[1][1] * v.y + a.m[1][2] * v.z,
          a.m[2][0] * v.x + a.m[2][1] * v.y + a.m[2][2] * v.z};
}
inline Mat3 operator*(const Mat3& a, const Mat3& b) {
  Mat3 r;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
  return r;
}
inline Mat3 transpose(const Mat3& a) {
  Mat3 r;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) r.m[i][j] = a.m[j][i];
  return r;
}
// Rotations of the axes (not of the vector) by angle a, about x, y and z.
inline Mat3 rotX(double a) { double c = cos(a), s = sin(a); return {{{1, 0, 0}, {0, c, s}, {0, -s, c}}}; }
inline Mat3 rotY(double a) { double c = cos(a), s = sin(a); return {{{c, 0, -s}, {0, 1, 0}, {s, 0, c}}}; }
inline Mat3 rotZ(double a) { double c = cos(a), s = sin(a); return {{{c, s, 0}, {-s, c, 0}, {0, 0, 1}}}; }

// Mean obliquity of the ecliptic (radians), Meeus 22.2.
inline double meanObliquity(double T) {
  return (23.0 + 26.0 / 60.0 + 21.448 / 3600.0) * D2R + (-46.8150 * T - 0.00059 * T * T + 0.001813 * T * T * T) * AS2R;
}

// Nutation in longitude and obliquity (radians), Meeus ch. 22 short series (good to about 0.5").
inline void nutation(double T, double* dPsi, double* dEps) {
  const double om = (125.04452 - 1934.136261 * T) * D2R;
  const double L = (280.4665 + 36000.7698 * T) * D2R, Lm = (218.3165 + 481267.8813 * T) * D2R;
  *dPsi = (-17.20 * sin(om) - 1.32 * sin(2 * L) - 0.23 * sin(2 * Lm) + 0.21 * sin(2 * om)) * AS2R;
  *dEps = (9.20 * cos(om) + 0.57 * cos(2 * L) + 0.10 * cos(2 * Lm) - 0.09 * cos(2 * om)) * AS2R;
}

// Precession from the J2000 mean equator to the mean equator of date (IAU 1976, Meeus 21.2).
inline Mat3 precessionFromJ2000(double T) {
  const double zeta = (2306.2181 * T + 0.30188 * T * T + 0.017998 * T * T * T) * AS2R;
  const double z = (2306.2181 * T + 1.09468 * T * T + 0.018203 * T * T * T) * AS2R;
  const double th = (2004.3109 * T - 0.42665 * T * T - 0.041833 * T * T * T) * AS2R;
  return rotZ(-z) * rotY(th) * rotZ(-zeta);
}

// Greenwich apparent sidereal time (radians), Meeus 12.4 plus the equation of the equinoxes.
inline double apparentSiderealTime(double unixSec, double dPsi, double eps) {
  const double d = julianDateUT(unixSec) - 2451545.0, T = d / 36525.0;
  const double gmst = norm360(280.46061837 + 360.98564736629 * d + 0.000387933 * T * T - T * T * T / 38710000.0);
  return gmst * D2R + dPsi * cos(eps);
}

// The observer's place in the true equator of date (AU), at sea level on the WGS84 ellipsoid (Meeus ch. 11).
inline Vec3 observerTrueEquator(double latDeg, double lonDeg, double gast) {
  const double lat = latDeg * D2R;
  const double ba = 1.0 - 1.0 / 298.257223563;
  const double u = atan(ba * tan(lat));
  const double rs = ba * sin(u), rc = cos(u);
  const double lst = gast + lonDeg * D2R, k = EARTH_RADIUS_KM / AU_KM;
  return {k * rc * cos(lst), k * rc * sin(lst), k * rs};
}

inline void toRaDec(Vec3 v, double* raHours, double* decDeg) {
  double ra = atan2(v.y, v.x) / D2R;
  if (ra < 0) ra += 360.0;
  *raHours = ra / 15.0;
  *decDeg = atan2(v.z, sqrt(v.x * v.x + v.y * v.y)) / D2R;
}

// One series of a VSOP87 coordinate: terms A cos(B + C tau), A in 1e-8 (rad or AU).
struct VsopTerm { double a, b, c; };
struct VsopSeries { const VsopTerm* t; int n; };
inline double vsopSum(const VsopSeries* s, int count, double tau) {
  double total = 0, tp = 1;
  for (int k = 0; k < count; k++) {
    double sum = 0;
    for (int i = 0; i < s[k].n; i++) sum += s[k].t[i].a * cos(s[k].t[i].b + s[k].t[i].c * tau);
    total += sum * tp;
    tp *= tau;
  }
  return total * 1e-8;
}

}  // namespace ephem

// A body's place as the finder needs it: where the mount is told to go, and how big it should look.
struct BodyPos {
  double raHours = 0;      // right ascension, 0..24, topocentric (seen from the observer, not the Earth's centre)
  double decDeg = 0;
  double altDeg = 0;       // altitude above the horizon (no refraction)
  double azDeg = 0;        // azimuth from north through east
  double distAU = 0;       // distance from the observer
  double diamArcsec = 0;   // apparent diameter (equatorial for Jupiter and Saturn; Saturn's globe, not the rings)
  double illum = 1;        // lit fraction of the disc, 0..1
  double brightLimbDeg = 0;  // position angle of the middle of the lit limb, from north through east
  double sunSepDeg = 0;    // angle from the Sun (for the night modes' Sun-distance limit)
};
