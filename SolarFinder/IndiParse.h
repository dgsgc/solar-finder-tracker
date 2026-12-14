#pragma once
// INDI mode (MountIndi.ino): reads the INDI server's XML stream, one character at a time, and keeps the
// few values the finder needs. No XML library (the board has little RAM to spare). Plain C++, so
// tools/indi_parse_check.cpp and the Mac simulator use the same code.
//
// The server sends each property as a vector of elements, first as def…Vector, then set…Vector when values
// change, for example:
//   <setNumberVector device="Telescope Simulator" name="EQUATORIAL_EOD_COORD" state="Busy" timestamp="2026-12-06T21:19:37">
//     <oneNumber name="RA">5.5</oneNumber><oneNumber name="DEC">-22.1</oneNumber></setNumberVector>
// Kept, per device and only for the properties in indiWanted():
//   "PROP.ELEM"  the element's value (a number; switches 1 On / 0 Off), in the order the server defined them;
//   "PROP#"      the property's state (0 Idle, 1 Ok, 2 Busy, 3 Alert), with a count of updates.
// Also: the latest message timestamp (the rig's clock, UTC), for the time.

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "SunPos.h"

inline bool indiWanted(const char* prop) {
  static const char* const names[] = {
      "CONNECTION", "DRIVER_INFO", "EQUATORIAL_EOD_COORD", "EQUATORIAL_COORD", "ON_COORD_SET", "GEOGRAPHIC_COORD",
      "TELESCOPE_TRACK_MODE", "TELESCOPE_TRACK_STATE", "TELESCOPE_TIMED_GUIDE_NS", "TELESCOPE_TIMED_GUIDE_WE",
      "GUIDE_RATE", "TELESCOPE_MOTION_NS", "TELESCOPE_MOTION_WE", "TELESCOPE_SLEW_RATE", "TELESCOPE_ABORT_MOTION",
      "TELESCOPE_PIER_SIDE", "TELESCOPE_PARK"};
  for (const char* n : names)
    if (!strcmp(prop, n)) return true;
  return false;
}

// A number as INDI writes it: decimal, or sexagesimal ("-22:30:15.5", "5 30 00").
inline bool indiNumber(const char* s, double* out) {
  while (isspace((unsigned char)*s)) s++;
  char* e;
  double v = strtod(s, &e);
  if (e == s) return false;
  if (*e == ':' || (*e == ' ' && isdigit((unsigned char)e[1]))) {
    const bool neg = *s == '-';
    double div = 60, a = fabs(v);
    while (*e == ':' || *e == ' ') {
      const char* p = e + 1;
      const double part = strtod(p, &e);
      if (e == p) break;
      a += part / div;
      div *= 60;
    }
    v = neg ? -a : a;
  }
  *out = v;
  return true;
}

struct IndiStore {
  static const int MAXD = 8, MAXV = 128;
  char dev[MAXD][40];
  int nd = 0;
  struct V { uint8_t d; char key[44]; double v; uint16_t n; } vals[MAXV];
  int nv = 0;
  double lastTs = -1;  // UTC (Unix seconds) of the latest timestamped message
  uint32_t tsSeq = 0;  // counts timestamps, so the caller can note when the latest arrived

  void clear() { nd = nv = 0; lastTs = -1; }
  int devIndex(const char* name, bool add) {
    for (int i = 0; i < nd; i++)
      if (!strcmp(dev[i], name)) return i;
    if (!add || nd >= MAXD) return -1;
    strncpy(dev[nd], name, sizeof(dev[0]) - 1);
    dev[nd][sizeof(dev[0]) - 1] = 0;
    return nd++;
  }
  V* find(int d, const char* key) {
    for (int i = 0; i < nv; i++)
      if (vals[i].d == d && !strcmp(vals[i].key, key)) return &vals[i];
    return nullptr;
  }
  void set(int d, const char* key, double v) {
    V* x = find(d, key);
    if (!x) {
      if (nv >= MAXV) return;
      x = &vals[nv++];
      x->d = (uint8_t)d;
      strncpy(x->key, key, sizeof(x->key) - 1);
      x->key[sizeof(x->key) - 1] = 0;
      x->n = 0;
    }
    x->v = v;
    x->n++;
  }
  // Removes a property (prop nullptr: everything of the device), keeping the order of the rest.
  void remove(int d, const char* prop) {
    const size_t pl = prop ? strlen(prop) : 0;
    int j = 0;
    for (int i = 0; i < nv; i++) {
      const bool gone = vals[i].d == d && (!prop || (!strncmp(vals[i].key, prop, pl) && (vals[i].key[pl] == '.' || vals[i].key[pl] == '#')));
      if (!gone) vals[j++] = vals[i];
    }
    nv = j;
  }
  // Value of "PROP.ELEM" (or "PROP#") for device d. False if it isn't there.
  bool get(int d, const char* key, double* v) {
    V* x = find(d, key);
    if (!x) return false;
    if (v) *v = x->v;
    return true;
  }
  bool has(int d, const char* prop) {
    char k[48];
    snprintf(k, sizeof(k), "%s#", prop);
    return find(d, k) != nullptr;
  }
  // The property's state (0 Idle, 1 Ok, 2 Busy, 3 Alert), or -1 if the device doesn't have it.
  int state(int d, const char* prop) {
    char k[48];
    snprintf(k, sizeof(k), "%s#", prop);
    V* x = find(d, k);
    return x ? (int)x->v : -1;
  }
  // How many times the property has been defined or updated.
  uint16_t updates(int d, const char* prop) {
    char k[48];
    snprintf(k, sizeof(k), "%s#", prop);
    V* x = find(d, k);
    return x ? x->n : 0;
  }
  // The idx-th element of a property, in the server's order: its name (after the '.') and value.
  bool element(int d, const char* prop, int idx, const char** name, double* v) {
    const size_t pl = strlen(prop);
    for (int i = 0; i < nv; i++) {
      if (vals[i].d != d || strncmp(vals[i].key, prop, pl) || vals[i].key[pl] != '.') continue;
      if (idx-- == 0) {
        if (name) *name = vals[i].key + pl + 1;
        if (v) *v = vals[i].v;
        return true;
      }
    }
    return false;
  }
};

class IndiParser {
  IndiStore* st;
  char tag[400];
  size_t tl = 0;
  bool inTag = false;
  char text[48];
  size_t txl = 0;
  int curDev = -1;  // the vector being read: its device, or -1 to skip it
  char curProp[40] = "";
  char kind = 0;    // 'N' number, 'S' switch, 'T' text (others skipped)
  char curElem[40] = "";
  bool inElem = false;

  // Copies attribute a's value ('…' or "…") from the tag into out.
  bool attr(const char* a, char* out, size_t n) {
    const size_t al = strlen(a);
    for (const char* p = tag; (p = strstr(p, a)) != nullptr; p += al) {
      if (p > tag && !isspace((unsigned char)p[-1])) continue;
      const char* q = p + al;
      while (isspace((unsigned char)*q)) q++;
      if (*q != '=') continue;
      q++;
      while (isspace((unsigned char)*q)) q++;
      const char quote = *q;
      if (quote != '"' && quote != '\'') continue;
      size_t j = 0;
      for (q++; *q && *q != quote; q++)
        if (j + 1 < n) out[j++] = *q;
      out[j] = 0;
      return true;
    }
    return false;
  }

  static int stateCode(const char* s) {
    if (!strcmp(s, "Ok")) return 1;
    if (!strcmp(s, "Busy")) return 2;
    if (!strcmp(s, "Alert")) return 3;
    return 0;
  }

  void endElement() {
    inElem = false;
    if (curDev < 0) return;
    text[txl] = 0;
    char* s = text;
    while (isspace((unsigned char)*s)) s++;
    double v;
    if (kind == 'S') v = !strncmp(s, "On", 2) ? 1 : 0;
    else if (!indiNumber(s, &v)) return;  // text that isn't a number (names, versions): not needed
    char key[48];
    snprintf(key, sizeof(key), "%s.%s", curProp, curElem);
    st->set(curDev, key, v);
  }

  void onTag() {
    tag[tl] = 0;
    if (tag[0] == '?' || tag[0] == '!') return;
    if (tag[0] == '/') {
      const char* name = tag + 1;
      if (inElem && (!strncmp(name, "def", 3) || !strncmp(name, "one", 3)) && !strstr(name, "Vector")) endElement();
      else if (strstr(name, "Vector")) curDev = -1;
      return;
    }
    const bool selfClose = tl && tag[tl - 1] == '/';
    char name[24];
    size_t i = 0;
    while (tag[i] && !isspace((unsigned char)tag[i]) && tag[i] != '/' && i + 1 < sizeof(name)) { name[i] = tag[i]; i++; }
    name[i] = 0;
    const size_t nl = strlen(name);
    const bool vec = nl > 9 && !strcmp(name + nl - 6, "Vector") && (!strncmp(name, "def", 3) || !strncmp(name, "set", 3));
    if (vec) {
      char d[40], p[40], s[12], ts[32];
      if (attr("timestamp", ts, sizeof(ts))) {
        const double u = sunParseIsoUtc(ts);
        if (u > 0) { st->lastTs = u; st->tsSeq++; }
      }
      curDev = -1;
      if (!attr("device", d, sizeof(d)) || !attr("name", p, sizeof(p)) || !indiWanted(p)) return;
      kind = name[3];
      if (kind != 'N' && kind != 'S' && kind != 'T') return;
      const int di = st->devIndex(d, true);
      if (di < 0) return;
      strncpy(curProp, p, sizeof(curProp) - 1);
      curProp[sizeof(curProp) - 1] = 0;
      char key[48];
      snprintf(key, sizeof(key), "%s#", p);
      if (attr("state", s, sizeof(s))) st->set(di, key, stateCode(s));
      else {
        double old = 0;
        st->get(di, key, &old);
        st->set(di, key, old);
      }
      if (!selfClose) curDev = di;
      return;
    }
    if (!strcmp(name, "delProperty")) {
      char d[40], p[40];
      if (!attr("device", d, sizeof(d))) return;
      const int di = st->devIndex(d, false);
      if (di < 0) return;
      st->remove(di, attr("name", p, sizeof(p)) ? p : nullptr);
      return;
    }
    const bool elem = (!strncmp(name, "def", 3) || !strncmp(name, "one", 3)) && strlen(name) > 3;
    if (elem && curDev >= 0 && !selfClose && attr("name", curElem, sizeof(curElem))) {
      inElem = true;
      txl = 0;
    }
  }

 public:
  explicit IndiParser(IndiStore* s) : st(s) {}
  void reset() { tl = txl = 0; inTag = inElem = false; curDev = -1; }
  void feed(char c) {
    if (inTag) {
      if (c == '>') { inTag = false; onTag(); return; }
      if (tl + 1 < sizeof(tag)) tag[tl++] = c;
      return;
    }
    if (c == '<') { inTag = true; tl = 0; return; }
    if (inElem && txl + 1 < sizeof(text)) text[txl++] = c;
  }
  void feed(const char* s, size_t n) { for (size_t i = 0; i < n; i++) feed(s[i]); }
};
