#pragma once
// What the finder is pointed at: the Sun (always, until a night mode is asked for) or, for the add-ons
//, the Moon or a planet. Its position, tracking rate and the night modes' safety rule.
// Plain C++ (no Arduino), so tools/test_skybody.cpp checks it on the Mac.
//
// The night rule (owner, 14 Dec 2026): a night body is only looked for with night moves turned on, the Sun 20 deg
// or more from it, and the body 10 deg or more up. Planets also wait for the end of civil twilight (Sun 6 deg
// down), as they can't be seen sooner at the finder's ~1' a pixel. The film check comes on top, once measured.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "MoonPos.h"

enum class SkyBody : uint8_t { SUN, MOON, VENUS, MARS, JUPITER, SATURN };

constexpr float NIGHT_MIN_SUN_SEP_DEG = 20.0f;   // owner, 14 Dec 2026
constexpr float NIGHT_MIN_ALT_DEG = 10.0f;       // lower, the haze and the mount's limits
constexpr int NIGHT_MAX_AEC = 1200, NIGHT_MAX_GAIN = 30;  // the camera's longest exposure (lines) and most gain
constexpr float MOON_MAX_SUN_ALT_DEG = -0.833f;  // sunset. The filters are off, and the path of a slew isn't checked against the Sun (owner, 27 Dec 2026)
constexpr float PLANET_MAX_SUN_ALT_DEG = -6.0f;  // end of civil twilight

struct SkyBodyPos {
  double raHours = 0, decDeg = 0;  // JNow or J2000, as asked
  double altDeg = 0;
  double sunSepDeg = 0;            // 0 for the Sun itself
  double sunAltDeg = 0;
  double diamArcsec = 0;           // the Sun's is not used (SUN_DIAMETER_RAD stays the Sun's size)
  double illum = 1;                // lit fraction
};

inline const char* skyBodyName(SkyBody b) {
  static const char* const n[] = {"Sun", "Moon", "Venus", "Mars", "Jupiter", "Saturn"};
  return n[(int)b];
}

// "moon", "Jupiter", … (any case). False if it isn't one.
inline bool skyBodyFromName(const char* s, SkyBody* out) {
  for (int i = 0; i <= (int)SkyBody::SATURN; i++)
    if (!strcasecmp(s, skyBodyName((SkyBody)i))) { *out = (SkyBody)i; return true; }
  return false;
}

// Alpaca TrackingRate: 0 sidereal, 1 lunar, 2 solar. The ASIAIR's names for the same.
inline int skyBodyAlpacaRate(SkyBody b) { return b == SkyBody::SUN ? 2 : b == SkyBody::MOON ? 1 : 0; }
inline const char* skyBodyAirRate(SkyBody b) { return b == SkyBody::SUN ? "Solar" : b == SkyBody::MOON ? "Lunar" : "Sidereal"; }
// Held (Sun, Moon) or centred once (planets: too small to hold, see the plan).
inline bool skyBodyHeld(SkyBody b) { return b == SkyBody::SUN || b == SkyBody::MOON; }

inline SkyBodyPos skyBodyPosition(SkyBody b, double unixSec, double latDeg, double lonDeg, bool j2000) {
  SkyBodyPos p;
  const SunPos s = sunPosition(unixSec, latDeg, lonDeg, j2000);
  p.sunAltDeg = s.altDeg;
  if (b == SkyBody::SUN) {
    p.raHours = s.raHours; p.decDeg = s.decDeg; p.altDeg = s.altDeg;
    return p;
  }
  const BodyPos q = b == SkyBody::MOON ? moonPosition(unixSec, latDeg, lonDeg, j2000)
                                       : planetPosition((PlanetId)((int)b - (int)SkyBody::VENUS), unixSec, latDeg, lonDeg, j2000);
  p.raHours = q.raHours; p.decDeg = q.decDeg; p.altDeg = q.altDeg;
  p.sunSepDeg = q.sunSepDeg; p.diamArcsec = q.diamArcsec; p.illum = q.illum;
  return p;
}

// Why the finder mustn't look for a night body now, or nullptr if it may. Not for the Sun (its own rules stay where
// they are in the firmware). why: room for the text.
inline const char* nightRefusal(SkyBody b, const SkyBodyPos& p, bool nightMovesOn, char* why, size_t n) {
  const char* name = skyBodyName(b);
  const char* the = b == SkyBody::MOON ? "the Moon" : name;  // "the Moon", "Mars"
  const char* The = b == SkyBody::MOON ? "The Moon" : name;
  if (b == SkyBody::SUN) return nullptr;
  if (!nightMovesOn) { snprintf(why, n, "Night moves are off: turn them on to find %s.", the); return why; }
  if (p.sunSepDeg < NIGHT_MIN_SUN_SEP_DEG) {
    snprintf(why, n, "%s is only %.1f\xC2\xB0 from the Sun (%.0f\xC2\xB0 or more needed, the finder's film is off).", The,
             p.sunSepDeg, (double)NIGHT_MIN_SUN_SEP_DEG);
    return why;
  }
  if (p.altDeg < NIGHT_MIN_ALT_DEG) {
    snprintf(why, n, "%s is too low (%.0f\xC2\xB0; %.0f\xC2\xB0 or more needed).", The, p.altDeg, (double)NIGHT_MIN_ALT_DEG);
    return why;
  }
  if (b == SkyBody::MOON && p.sunAltDeg > MOON_MAX_SUN_ALT_DEG) {
    snprintf(why, n, "The Moon has to wait until the Sun has set, because the solar filters come off for it.");
    return why;
  }
  if (b != SkyBody::MOON && p.sunAltDeg > PLANET_MAX_SUN_ALT_DEG) {
    snprintf(why, n, "Too light for %s yet: wait until the Sun is %.0f\xC2\xB0 down (now %.0f\xC2\xB0).", name,
             -(double)PLANET_MAX_SUN_ALT_DEG, p.sunAltDeg);
    return why;
  }
  return nullptr;
}
