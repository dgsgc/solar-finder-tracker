#pragma once
// Improv WiFi over USB serial (https://www.improv-wifi.com/serial/): the packets, with no Arduino code, so
// tools/improv_check.cpp can test them on the Mac. Improv.ino answers them.
//   "IMPROV" | version 1 | type | length | data | checksum (low byte of the sum of all before it)
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace improv {
constexpr uint8_t TYPE_STATE = 1, TYPE_ERROR = 2, TYPE_RPC = 3, TYPE_RESULT = 4;
constexpr uint8_t STATE_READY = 2, STATE_PROVISIONING = 3, STATE_PROVISIONED = 4;
constexpr uint8_t ERR_NONE = 0, ERR_BAD_PACKET = 1, ERR_UNKNOWN_CMD = 2, ERR_NO_CONNECT = 3, ERR_BUSY = 0xFF;
constexpr uint8_t CMD_WIFI = 1, CMD_STATE = 2, CMD_INFO = 3, CMD_SCAN = 4;
constexpr size_t MAX_PACKET = 9 + 255 + 1;

enum class Feed : uint8_t { TEXT, HEADER, INSIDE, PACKET, BAD };  // TEXT: not part of a packet

struct Parser {
  uint8_t buf[MAX_PACKET];
  size_t n = 0;
  uint32_t lastMs = 0;
  // One byte from the serial line. HEADER: "IMPROV" just completed (the bytes before looked like text).
  Feed feed(uint8_t b, uint32_t nowMs) {
    static const char HDR[] = "IMPROV";
    if (n && nowMs - lastMs > 2000) n = 0;  // a packet cut short doesn't swallow later commands
    lastMs = nowMs;
    if (n < 6) {
      if (b == (uint8_t)HDR[n]) { buf[n++] = b; return n == 6 ? Feed::HEADER : Feed::TEXT; }
      n = 0;
      if (b == 'I') buf[n++] = b;
      return Feed::TEXT;
    }
    buf[n++] = b;
    if (n == 7 && b != 1) { n = 0; return Feed::BAD; }
    if (n < 9 || n < (size_t)buf[8] + 10) return Feed::INSIDE;
    uint8_t sum = 0;
    for (size_t i = 0; i + 1 < n; i++) sum += buf[i];
    const bool ok = sum == buf[n - 1];
    n = 0;
    return ok ? Feed::PACKET : Feed::BAD;
  }
  uint8_t type() const { return buf[7]; }
  uint8_t len() const { return buf[8]; }
  const uint8_t* data() const { return buf + 9; }
};

// The network name and password in a CMD_WIFI's data. False if the lengths don't fit.
inline bool wifiArgs(const uint8_t* d, size_t len, char ssid[33], char pass[65]) {
  if (len < 2 || d[0] < 1 || d[0] > 32 || (size_t)d[0] + 2 > len) return false;
  const size_t p = 1 + d[0];
  if (d[p] > 64 || p + 1 + d[p] > len) return false;
  memcpy(ssid, d + 1, d[0]); ssid[d[0]] = 0;
  memcpy(pass, d + p + 1, d[p]); pass[d[p]] = 0;
  return true;
}

// Builds a packet (with its line end) in out, MAX_PACKET + 1 bytes. Returns its size.
inline size_t build(uint8_t* out, uint8_t type, const uint8_t* d, uint8_t len) {
  memcpy(out, "IMPROV", 6);
  out[6] = 1; out[7] = type; out[8] = len;
  if (len) memcpy(out + 9, d, len);
  uint8_t sum = 0;
  for (size_t i = 0; i < 9u + len; i++) sum += out[i];
  out[9 + len] = sum;
  out[10 + len] = '\n';
  return 11 + len;
}

// An answer's data: the command, the length, then strings with their lengths. Strings that don't fit are left out.
inline uint8_t result(uint8_t out[255], uint8_t cmd, const char* const* strs, int count) {
  size_t n = 2;
  for (int i = 0; i < count; i++) {
    const size_t l = strlen(strs[i]);
    if (n + 1 + l > 255) break;
    out[n++] = (uint8_t)l;
    memcpy(out + n, strs[i], l);
    n += l;
  }
  out[0] = cmd; out[1] = (uint8_t)(n - 2);
  return (uint8_t)n;
}
}  // namespace improv
