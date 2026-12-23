#pragma once
// Bright-star positions for the planet finder: which stars are near where the
// finder looks, so it doesn't take one for the planet (PointFind's starXY). Stars to V 4.5 from the Yale Bright
// Star Catalogue (BrightStars.h, 904 stars, ~14 kB of flash).
// Proper motion from 2000, then either the J2000 (astrometric) place or the apparent place of date (precession,
// nutation, annual aberration), as the mount drivers expect, the same as MoonPos.h / PlanetPos.h. Parallax (under
// 1" for these stars) is left out. tools/test_stars.cpp checks it against skyfield. Not used by the firmware yet.
#include "PlanetPos.h"
#include "BrightStars.h"

struct StarNear {
  int index;         // in BRIGHT_STARS
  double raHours;    // JNow apparent or J2000, as asked
  double decDeg;
  double sepDeg;     // from the centre asked about
  float vmag;
};

namespace ephem {

// Everything that depends only on the date, worked once for a run of stars.
struct StarFrame {
  double years = 0;       // since J2000.0
  bool j2000 = false;
  Mat3 toTrue;            // J2000 mean equator -> true equator of date
  Vec3 v;                 // Earth's velocity / c, in the J2000 equator (for aberration)
};

inline StarFrame starFrame(double unixSec, bool j2000) {
  StarFrame f;
  const double T = centuriesTT(unixSec);
  f.years = T * 100.0;
  f.j2000 = j2000;
  double dPsi, dEps;
  nutation(T, &dPsi, &dEps);
  const double eps0 = meanObliquity(T);
  const Mat3 prec = precessionFromJ2000(T);
  f.toTrue = rotX(-(eps0 + dEps)) * rotZ(-dPsi) * rotX(eps0) * prec;
  // Earth's velocity, ecliptic of date -> J2000 equator.
  f.v = transpose(prec) * (rotX(-eps0) * (earthVelocity(T) * (1.0 / C_AU_PER_DAY)));
  return f;
}

inline void starPlace(const BrightStar& s, const StarFrame& f, double* raHours, double* decDeg) {
  const double d0 = s.decDeg * D2R;
  const double ra = s.raDeg * D2R + s.pmRa * 1e-3 * AS2R * f.years / cos(d0);
  const double dec = d0 + s.pmDec * 1e-3 * AS2R * f.years;
  Vec3 u = {cos(dec) * cos(ra), cos(dec) * sin(ra), sin(dec)};
  if (!f.j2000) {
    u = u + f.v;  // first-order annual aberration (good to about 0.001")
    u = f.toTrue * (u * (1.0 / length(u)));
  }
  toRaDec(u, raHours, decDeg);
}

}  // namespace ephem

// One star's place: J2000 astrometric (j2000) or apparent of date.
inline void starPosition(int index, double unixSec, bool j2000, double* raHours, double* decDeg) {
  ephem::starPlace(BRIGHT_STARS[index], ephem::starFrame(unixSec, j2000), raHours, decDeg);
}

// Stars to magLimit within radiusDeg of (raHours, decDeg), given in the same frame as j2000 says, nearest first.
// Returns how many were put in out (at most maxOut).
inline int starsNear(double raHours, double decDeg, double radiusDeg, double unixSec, bool j2000, float magLimit,
                     StarNear* out, int maxOut) {
  using namespace ephem;
  const StarFrame f = starFrame(unixSec, j2000);
  const double a0 = raHours * 15 * D2R, d0 = decDeg * D2R, cr = cos(radiusDeg * D2R);
  // A quick test on the catalogue place first (stars move under 0.6 deg from it in 2000-2050), then the exact one.
  const double crLoose = cos(fmin(180.0, radiusDeg + 1.0) * D2R);
  const Vec3 c = {cos(d0) * cos(a0), cos(d0) * sin(a0), sin(d0)};
  const Vec3 c2000 = f.j2000 ? c : transpose(f.toTrue) * c;
  int n = 0;
  for (int i = 0; i < BRIGHT_STAR_COUNT; i++) {
    const BrightStar& s = BRIGHT_STARS[i];
    if (s.vmag > magLimit * 100.0f) continue;
    const double sa = s.raDeg * D2R, sd = s.decDeg * D2R;
    if (dot(c2000, Vec3{cos(sd) * cos(sa), cos(sd) * sin(sa), sin(sd)}) < crLoose) continue;
    double ra, dec;
    starPlace(s, f, &ra, &dec);
    const double a = ra * 15 * D2R, d = dec * D2R;
    const double cs = dot(c, Vec3{cos(d) * cos(a), cos(d) * sin(a), sin(d)});
    if (cs < cr) continue;
    StarNear st{i, ra, dec, acos(fmin(1.0, cs)) / D2R, s.vmag / 100.0f};
    // Insert, nearest first; when full, keep the nearest maxOut.
    int pos;
    if (n < maxOut) pos = n++;
    else if (maxOut > 0 && st.sepDeg < out[maxOut - 1].sepDeg) pos = maxOut - 1;
    else continue;
    while (pos > 0 && out[pos - 1].sepDeg > st.sepDeg) { out[pos] = out[pos - 1]; pos--; }
    out[pos] = st;
  }
  return n;
}
