// Runs the finder's own Alpaca reply parsers (AlpacaParse.h, SunPos.h) over replies saved from a real
// Alpaca server by alpaca_check.py, so a format the firmware can't read shows up on the Mac.
// Input on stdin, one reply per line: <what>\t<reply body>. Output: one line per reply, then the Sun.
//   c++ -std=c++17 -I ../SolarFinder alpaca_parse_check.cpp -o /tmp/apc && /tmp/apc < replies.tsv
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "AlpacaParse.h"
#include "SunPos.h"

int main() {
  static char line[65536];
  double lat = 0, lon = 0, utc = -1, eq = 1;
  bool haveLat = false, haveLon = false;
  int bad = 0;
  while (fgets(line, sizeof(line), stdin)) {
    line[strcspn(line, "\r\n")] = 0;
    char* tab = strchr(line, '\t');
    if (!tab) continue;
    *tab = 0;
    const char* what = line;
    const char* body = tab + 1;
    char msg[90];
    const int e = apError(body, msg, sizeof(msg));
    if (e) { printf("%-26s error %d: %s\n", what, e, msg); continue; }
    double v;
    bool b;
    char s[96];
    if (!strcmp(what, "/management/v1/configureddevices")) {
      const int d = apFirstDevice(body, "Telescope", s, sizeof(s));
      printf("%-26s telescope device %d '%s'\n", what, d, d >= 0 ? s : "");
      if (d < 0) bad++;
    } else if (!strcmp(what, "trackingrates")) {
      printf("%-26s solar rate (2) offered: %s\n", what, apArrayHas(body, 2) ? "yes" : "no");
    } else if (!strcmp(what, "utcdate")) {
      if (apString(body, "Value", s, sizeof(s)) && (utc = sunParseIsoUtc(s)) > 0)
        printf("%-26s '%s' -> unix %.1f\n", what, s, utc);
      else { printf("%-26s NOT READABLE: %.80s\n", what, body); bad++; }
    } else if (!strncmp(what, "can", 3) || !strcmp(what, "connected") || !strcmp(what, "slewing") ||
               !strcmp(what, "atpark") || !strcmp(what, "tracking") || !strcmp(what, "ispulseguiding")) {
      if (apBool(body, "Value", &b)) printf("%-26s %s\n", what, b ? "true" : "false");
      else { printf("%-26s NOT A BOOL: %.80s\n", what, body); bad++; }
    } else if (apNumber(body, "Value", &v)) {
      printf("%-26s %.6f\n", what, v);
      if (!strcmp(what, "sitelatitude")) lat = v, haveLat = true;
      if (!strcmp(what, "sitelongitude")) lon = v, haveLon = true;
      if (!strcmp(what, "equatorialsystem")) eq = v;
    } else {
      printf("%-26s (no number; ok for PUTs) %.60s\n", what, body);
    }
  }
  if (haveLat && haveLon && utc > 0) {
    const SunPos p = sunPosition(utc, lat, lon, eq == 2);
    printf("SUN %.6f %.5f %.2f\n", p.raHours, p.decDeg, p.altDeg);
  }
  return bad ? 1 : 0;
}
