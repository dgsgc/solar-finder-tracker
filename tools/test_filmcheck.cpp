// Tests for the film check rule (SolarFinder/FilmCheck.h), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_filmcheck.cpp -o /tmp/test_filmcheck && /tmp/test_filmcheck
#include <stdio.h>
#include <string.h>
#include "FilmCheck.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}

int main() {
  char why[200];
  check(!FILM_CHECK_DEFAULT, "off by default (until the bright-cloud test sets the level)");
  check(filmRefusal(false, 40, 250, why, sizeof why) == nullptr, "turned off: never refuses, even a white sky");
  check(filmRefusal(true, 40, 12, why, sizeof why) == nullptr, "on, by day, dark sky (film on): starts");
  check(filmRefusal(true, 40, FILM_SKY_LEVEL, why, sizeof why) == nullptr, "on, sky exactly at the level: starts");
  check(filmRefusal(true, 40, FILM_SKY_LEVEL + 1, why, sizeof why) && strstr(why, "film"), "on, by day, bright sky (film off): refused");
  printf("      \"%s\"\n", why);
  check(filmRefusal(true, -10, 200, why, sizeof why) == nullptr, "on, at night: not this check's business");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
