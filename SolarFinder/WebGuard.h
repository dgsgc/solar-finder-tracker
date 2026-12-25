// Commands from other websites are ignored (24 Dec 2026). Any page open in a browser on the same WiFi can send
// requests to the finder without the user knowing. Reading the answers is already blocked by the browser; this stops
// the commands themselves (/cmd, /set, /scan, /airkey, /update, /night):
// - They must be POSTs. A page can also send a GET, hidden as a picture or a link, and a browser puts nothing
//   dependable on those to tell where they came from. The finder's own page uses POST for all of them.
// - Browsers put the page's address (Origin) on every POST: it must be the finder's own, as the browser reached it.
//   Scripts and curl send no Origin and still work, with POST (curl -X POST).
// Not a password: anyone on the same WiFi can still open the finder's page (no login, the owner's decision).
// Plain C++ (no Arduino); tools/test_webguard.cpp checks it.
#pragma once
#include <string.h>
#include <strings.h>

// Why a command mustn't be done, or nullptr when it's fine. origin: the Origin header, "" when there's none.
// host: the Host header.
inline const char* webRefusal(bool isPost, const char* origin, const char* host) {
  if (!isPost) return "Not done: commands to the finder must be sent as POST. Use the finder's own page, or curl -X POST.";
  if (!origin[0]) return nullptr;
  if (!strncasecmp(origin, "http://", 7) && host[0] && !strcasecmp(origin + 7, host)) return nullptr;
  return "Not done: this came from another website, not from the finder's own page.";
}
