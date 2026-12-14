// Runs the firmware's INDI parser (SolarFinder/IndiParse.h) over XML on stdin and prints what it kept,
// one "device<TAB>key<TAB>value<TAB>updates" line each, then the latest timestamp. Used by indi_check.py.
//   c++ -std=c++17 -I SolarFinder tools/indi_parse_check.cpp -o indi_parse_check
#include <stdio.h>
#include "IndiParse.h"

static IndiStore st;
int main() {
  IndiParser p(&st);
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), stdin)) > 0) p.feed(buf, n);
  for (int i = 0; i < st.nv; i++) printf("%s\t%s\t%.8g\t%u\n", st.dev[st.vals[i].d], st.vals[i].key, st.vals[i].v, st.vals[i].n);
  printf("timestamp\t%.0f\n", st.lastTs);
  return 0;
}
