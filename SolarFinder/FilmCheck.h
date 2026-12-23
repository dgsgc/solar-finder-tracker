#pragma once
// The film check: with the solar film on, a daytime sky looks nearly
// black to the finder; with it off, bright. Before the Sun mode looks for the Sun by day, a bright sky means the
// film is off: refuse. OFF BY DEFAULT (FILM_CHECK_DEFAULT) until FILM_SKY_LEVEL is set from the owner's
// bright-cloud test (a bright overcast sky through the film is the hardest case for it).
// Plain C++ (no Arduino); tools/test_filmcheck.cpp checks it.
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>

constexpr bool FILM_CHECK_DEFAULT = false;  // off until the level below is measured
// The sky's median level (0-255) above which the film is taken to be off, by day, at the exposure the finder is
// using. SET FROM THE BRIGHT-CLOUD TEST: the brightest overcast sky through the film, with a safe margin. This
// value is a placeholder, not a measurement.
constexpr int FILM_SKY_LEVEL = 60;
constexpr float FILM_DAY_SUN_ALT_DEG = 0.0f;  // the check is for the day: the Sun above the horizon

// Why the Sun mode mustn't start now, or nullptr. on: the check is turned on. skyLevel: the frame's median.
inline const char* filmRefusal(bool on, double sunAltDeg, int skyLevel, char* why, size_t n) {
  if (!on || sunAltDeg < FILM_DAY_SUN_ALT_DEG || skyLevel <= FILM_SKY_LEVEL) return nullptr;
  snprintf(why, n, "The sky looks bright to the finder (level %d): is the solar film off? Put it back on before "
           "looking for the Sun.", skyLevel);
  return why;
}

// After a night run: the reminder to put the film back.
constexpr const char* FILM_BACK_ON = "Put the solar film back on the finder before using it on the Sun.";
