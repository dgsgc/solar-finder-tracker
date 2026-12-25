// Tests for the rule that ignores other websites' commands (SolarFinder/WebGuard.h), run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_webguard.cpp -o /tmp/test_webguard && /tmp/test_webguard
#include <stdio.h>
#include "WebGuard.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}
static bool ok(bool post, const char* origin, const char* host) { return !webRefusal(post, origin, host); }

int main() {
  check(ok(true, "http://sft.local", "sft.local"), "own page at sft.local");
  check(ok(true, "http://192.168.4.1", "192.168.4.1"), "own page at the hotspot address");
  check(ok(true, "http://192.168.1.50", "192.168.1.50"), "own page at its address on another WiFi");
  check(ok(true, "http://sft.local:8080", "sft.local:8080"), "own page through another port");
  check(ok(true, "http://SFT.local", "sft.local"), "capitals don't matter");
  check(ok(true, "", "sft.local"), "a script or curl: no Origin");
  check(!ok(true, "https://example.com", "sft.local"), "another website");
  check(!ok(true, "http://example.com", "sft.local"), "another website, plain http");
  check(!ok(true, "null", "sft.local"), "a page that hides its address, or a file");
  check(!ok(true, "http://sft.local.example.com", "sft.local"), "a name that starts the same");
  check(!ok(true, "http://sft.loca", "sft.local"), "a name cut short");
  check(!ok(true, "https://sft.local", "sft.local"), "https: the finder has none");
  check(!ok(true, "http://sft.local:8080", "sft.local"), "another program at the same name");
  check(!ok(true, "http://192.168.1.51", "192.168.1.50"), "another device on the same WiFi");
  check(!ok(true, "http://", ""), "no Host");
  check(!ok(false, "", "sft.local"), "GET (a hidden picture, a link)");
  check(!ok(false, "http://sft.local", "sft.local"), "not a POST, whatever it says");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
