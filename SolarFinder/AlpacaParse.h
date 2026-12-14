#pragma once
// Reads the few values PC mode needs out of ASCOM Alpaca's JSON replies, without a JSON library
// (the board has little RAM to spare). Plain C++, so tools/test_alpaca_parse.cpp tests it on the Mac.
//
// Replies look like {"Value":12.5,"ClientTransactionID":3,"ServerTransactionID":9,"ErrorNumber":0,"ErrorMessage":""}.
// Discovery replies look like {"AlpacaPort":11111}.

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// Pointer to the first character of the value for "key" (case-insensitive key match), or nullptr.
// Only searches [s, end) (end nullptr = to the end of the string).
inline const char* apFind(const char* s, const char* key, const char* end = nullptr) {
  if (!s) return nullptr;
  if (!end) end = s + strlen(s);
  const size_t kl = strlen(key);
  for (const char* p = s; p + kl + 2 < end; p++) {
    if (*p != '"' || p[kl + 1] != '"' || strncasecmp(p + 1, key, kl) != 0) continue;
    const char* q = p + kl + 2;
    while (q < end && isspace((unsigned char)*q)) q++;
    if (q >= end || *q != ':') continue;
    q++;
    while (q < end && isspace((unsigned char)*q)) q++;
    return q < end ? q : nullptr;
  }
  return nullptr;
}

inline bool apNumber(const char* s, const char* key, double* out, const char* end = nullptr) {
  const char* v = apFind(s, key, end);
  if (!v) return false;
  char* e;
  const double d = strtod(v, &e);
  if (e == v) return false;
  *out = d;
  return true;
}

inline bool apBool(const char* s, const char* key, bool* out) {
  const char* v = apFind(s, key);
  if (!v) return false;
  if (!strncasecmp(v, "true", 4)) { *out = true; return true; }
  if (!strncasecmp(v, "false", 5)) { *out = false; return true; }
  return false;
}

// Copies the string value starting at v (simple escapes only). False if it isn't a string.
inline bool apStringAt(const char* v, char* out, size_t n) {
  if (!v || *v != '"' || n == 0) return false;
  size_t j = 0;
  for (v++; *v && *v != '"'; v++) {
    char c = *v;
    if (c == '\\' && v[1]) { v++; c = *v == 'n' ? ' ' : *v; }
    if (j + 1 < n) out[j++] = c;
  }
  out[j] = 0;
  return *v == '"';
}

// Copies the string value of "key". False if the key is missing or not a string.
inline bool apString(const char* s, const char* key, char* out, size_t n, const char* end = nullptr) {
  return apStringAt(apFind(s, key, end), out, n);
}

// Alpaca error in a device reply: returns the ErrorNumber (0 = none) and copies the message.
// A reply with no ErrorNumber at all counts as error -1.
inline int apError(const char* s, char* msg, size_t n) {
  double num;
  if (msg && n) msg[0] = 0;
  if (!apNumber(s, "ErrorNumber", &num)) {
    if (msg && n) strncpy(msg, "reply not understood", n - 1), msg[n - 1] = 0;
    return -1;
  }
  if (num != 0 && msg) apString(s, "ErrorMessage", msg, n);
  return (int)num;
}

// True if "Value" is an array that contains the whole number want (e.g. TrackingRates contains 2, solar).
inline bool apArrayHas(const char* s, int want) {
  const char* v = apFind(s, "Value");
  if (!v || *v != '[') return false;
  for (v++; *v && *v != ']';) {
    char* e;
    const long x = strtol(v, &e, 10);
    if (e == v) { v++; continue; }
    if (x == want) return true;
    v = e;
  }
  return false;
}

// /management/v1/configureddevices: the DeviceNumber of the first device of the given type
// ("Telescope"), or -1. Its name goes in name (may be empty).
inline int apFirstDevice(const char* s, const char* type, char* name, size_t n) {
  if (name && n) name[0] = 0;
  const char* p = s;
  while ((p = apFind(p, "DeviceType")) != nullptr) {
    char t[24];
    if (apStringAt(p, t, sizeof(t)) && !strcasecmp(t, type)) {
      // The object round this DeviceType: back to its '{', on to its '}' (no nested objects).
      const char* a = p;
      while (a > s && *a != '{') a--;
      const char* b = strchr(p, '}');
      if (!b) return -1;
      double num;
      if (!apNumber(a, "DeviceNumber", &num, b)) return -1;
      if (name && n) apString(a, "DeviceName", name, n, b);
      return (int)num;
    }
    p++;
  }
  return -1;
}
