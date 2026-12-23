#pragma once
// Venus, Mars, Jupiter and Saturn positions for the planet add-on, beside SunPos.h.
// Plain C++ (no Arduino); tools/test_ephem.cpp checks it against a reference ephemeris on the Mac.
//
// Heliocentric positions from truncated VSOP87D (Vsop87.h, Meeus Appendix III), light time, annual aberration,
// nutation, and the observer's place on the Earth (topocentric). Same calling style as sunPosition():
//   BodyPos p = planetPosition(PLANET_JUPITER, unixSec, latDeg, lonDeg, j2000);
// j2000 true: J2000 (astrometric) coordinates, for a mount driver whose EquatorialSystem is 2; the driver adds
// precession, nutation and aberration itself. false: apparent coordinates of date (JNow), what most mounts use.

#include "EphemCommon.h"
#include "Vsop87.h"
#include "SunPos.h"

enum PlanetId { PLANET_VENUS, PLANET_MARS, PLANET_JUPITER, PLANET_SATURN };

namespace ephem {

// Heliocentric ecliptic position (AU) on the mean ecliptic and equinox of date, FK5 frame (Meeus 32.3).
inline Vec3 helioOfDate(const vsop::Planet& p, double T) {
  const double tau = T / 10.0;
  const double L = vsopSum(p.L, p.nL, tau), B = vsopSum(p.B, p.nB, tau), R = vsopSum(p.R, p.nR, tau);
  const double lp = L - (1.397 * T + 0.00031 * T * T) * D2R;
  const double dL = (-0.09033 + 0.03916 * (cos(lp) + sin(lp)) * tan(B)) * AS2R;
  const double dB = 0.03916 * (cos(lp) - sin(lp)) * AS2R;
  return fromSpherical(L + dL, B + dB, R);
}

// The Earth's heliocentric velocity (AU per day) on the ecliptic of date, for the aberration.
inline Vec3 earthVelocity(double T) {
  const double h = 0.05;  // days
  const Vec3 a = helioOfDate(vsop::EARTH, T - h / 36525.0), b = helioOfDate(vsop::EARTH, T + h / 36525.0);
  return (b - a) * (1.0 / (2 * h));
}

inline const vsop::Planet& planetSeries(PlanetId p) {
  switch (p) {
    case PLANET_VENUS: return vsop::VENUS;
    case PLANET_MARS: return vsop::MARS;
    case PLANET_JUPITER: return vsop::JUPITER;
    default: return vsop::SATURN;
  }
}
// Apparent diameter at 1 AU (arcsec): Venus, Mars, Jupiter (equatorial), Saturn (equatorial, globe only).
inline double planetDiamAt1AU(PlanetId p) {
  static const double d[] = {16.68, 9.36, 196.94, 165.6};
  return d[p];
}

// From geocentric vectors on the ecliptic of date (AU) to what the finder needs. gApp: the direction the body is
// seen in (aberration included); gAstro: the astrometric direction (no aberration), for J2000 output; sun: the
// Sun's geocentric position. Takes off the observer's place, rotates to the equator, and works out altitude,
// azimuth, the lit fraction and the bright limb's position angle.
inline BodyPos finishPosition(Vec3 gApp, Vec3 gAstro, Vec3 sun, double T, double unixSec, double latDeg,
                              double lonDeg, bool j2000, bool geocentric = false) {
  double dPsi, dEps;
  nutation(T, &dPsi, &dEps);
  const double eps0 = meanObliquity(T), eps = eps0 + dEps;
  const Mat3 toTrue = rotX(-eps) * rotZ(-dPsi);  // ecliptic of date -> true equator of date
  const double gast = apparentSiderealTime(unixSec, dPsi, eps);
  const Vec3 obs = geocentric ? Vec3{} : transpose(toTrue) * observerTrueEquator(latDeg, lonDeg, gast);

  const Vec3 topo = gApp - obs;
  const Vec3 eq = toTrue * topo;
  BodyPos p;
  double ra, dec;
  toRaDec(eq, &ra, &dec);
  p.distAU = length(topo);
  p.altDeg = altitudeOf(ra, dec, unixSec, latDeg, lonDeg);
  const double ha = gast + lonDeg * D2R - ra * 15.0 * D2R, lat = latDeg * D2R, d = dec * D2R;
  p.azDeg = norm360(atan2(sin(ha), cos(ha) * sin(lat) - tan(d) * cos(lat)) / D2R + 180.0);

  // Lit fraction from the phase angle (Sun - body - observer), and the bright limb (Meeus 48.5).
  const Vec3 toSun = sun - topo;
  const double cosI = dot(toSun, topo * -1.0) / (length(toSun) * p.distAU);
  p.illum = (1.0 + cosI) / 2.0;
  double sra, sdec;
  toRaDec(toTrue * sun, &sra, &sdec);
  const double a0 = sra * 15 * D2R, d0 = sdec * D2R, a = ra * 15 * D2R;
  p.brightLimbDeg = norm360(atan2(cos(d0) * sin(a0 - a), sin(d0) * cos(d) - cos(d0) * sin(d) * cos(a0 - a)) / D2R);
  p.sunSepDeg = acos(fmax(-1.0, fmin(1.0, dot(sun, topo) / (length(sun) * p.distAU)))) / D2R;

  if (j2000) {
    const Mat3 toJ2000 = transpose(precessionFromJ2000(T)) * rotX(-eps0);
    toRaDec(toJ2000 * (gAstro - obs), &ra, &dec);
  }
  p.raHours = ra;
  p.decDeg = dec;
  return p;
}

}  // namespace ephem

// geocentric: seen from the Earth's centre (for the textbook checks in the tests), not from the observer.
inline BodyPos planetPosition(PlanetId planet, double unixSec, double latDeg, double lonDeg, bool j2000,
                              bool geocentric = false) {
  using namespace ephem;
  const double T = centuriesTT(unixSec);
  const vsop::Planet& series = planetSeries(planet);
  const Vec3 earth = helioOfDate(vsop::EARTH, T);
  // Light time: where the planet was when the light we see left it (two passes are plenty).
  Vec3 g = helioOfDate(series, T) - earth;
  for (int i = 0; i < 2; i++) g = helioOfDate(series, T - length(g) * LIGHT_DAYS_PER_AU / 36525.0) - earth;
  const Vec3 gApp = g + earthVelocity(T) * (length(g) / C_AU_PER_DAY);
  BodyPos p = finishPosition(gApp, g, earth * -1.0, T, unixSec, latDeg, lonDeg, j2000, geocentric);
  p.diamArcsec = planetDiamAt1AU(planet) / p.distAU;
  return p;
}
