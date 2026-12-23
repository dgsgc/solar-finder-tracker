// Tests the USB WiFi setup packets (SolarFinder/ImprovPacket.h) on the Mac:
//   c++ -std=c++17 improv_check.cpp -o /tmp/improv_check && /tmp/improv_check
#include <stdio.h>
#include <string>
#include "../SolarFinder/ImprovPacket.h"
using namespace improv;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static Feed all(Parser& p, const uint8_t* d, size_t n, uint32_t t = 0) { Feed f = Feed::TEXT; for (size_t i = 0; i < n; i++) f = p.feed(d[i], t); return f; }
int main() {
  Parser p;
  uint8_t out[MAX_PACKET + 1], d[255];
  char s[33], w[65];
  // The standard's own example shape: name "MyWirelessAP", password "mysecurepassword"; a password with a line end and 'I' in it.
  const std::string n = "MyWirelessAP", k = "I\nIMPROV pass";
  std::string a; a += (char)n.size(); a += n; a += (char)k.size(); a += k;
  std::string r; r += (char)CMD_WIFI; r += (char)a.size(); r += a;
  size_t len = build(out, TYPE_RPC, (const uint8_t*)r.data(), r.size());
  CHECK(all(p, out, len - 1) == Feed::PACKET);
  CHECK(p.type() == TYPE_RPC && p.data()[0] == CMD_WIFI);
  CHECK(wifiArgs(p.data() + 2, p.data()[1], s, w) && n == s && k == w);
  CHECK(p.feed('\n', 0) == Feed::TEXT);
  out[12] ^= 1; CHECK(all(p, out, len - 1) == Feed::BAD); out[12] ^= 1;
  CHECK(all(p, (const uint8_t*)"status\nIMP", 10) == Feed::TEXT);  // typed text stays text
  CHECK(all(p, (const uint8_t*)"IMPROV", 6) == Feed::HEADER);       // ...and a false start doesn't hide a packet
  p.n = 0;
  CHECK(all(p, out, 20) == Feed::INSIDE && p.feed('s', 3000) == Feed::TEXT);  // cut short: let go after 2 s
  p.n = 0;
  // Lengths that don't fit are refused; the longest allowed are taken.
  const uint8_t b1[] = {33, 'a', 0}, b2[] = {1, 'a', 9, 'x'}, b3[] = {0, 0}, b4[] = {1, 'a'};
  CHECK(!wifiArgs(b1, 3, s, w)); CHECK(!wifiArgs(b2, 4, s, w)); CHECK(!wifiArgs(b3, 2, s, w)); CHECK(!wifiArgs(b4, 2, s, w)); CHECK(!wifiArgs(b4, 0, s, w));
  std::string m; m += (char)32; m += std::string(32, 'n'); m += (char)64; m += std::string(64, 'p');
  CHECK(wifiArgs((const uint8_t*)m.data(), m.size(), s, w) && strlen(s) == 32 && strlen(w) == 64);
  // The biggest packet, and answers that would overflow.
  memset(d, 'x', 255); len = build(out, TYPE_RESULT, d, 255); CHECK(len == MAX_PACKET + 1 && all(p, out, len - 1) == Feed::PACKET);
  const std::string big(200, 'z'); const char* two[] = {big.c_str(), big.c_str()};
  CHECK(result(d, CMD_INFO, two, 2) == 203 && d[1] == 201);
  CHECK(result(d, CMD_SCAN, nullptr, 0) == 2 && d[1] == 0);
  printf(bad ? "%d failed\n" : "Improv packets: all checks passed\n", bad);
  return bad != 0;
}
