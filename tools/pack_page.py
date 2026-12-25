#!/usr/bin/env python3
"""Compresses the web page (SolarFinder/Page.h) into SolarFinder/PageGz.h. Run it after every change to Page.h:
    python3 tools/pack_page.py
The build stops with a reminder if the two don't match.
"""
import gzip
import pathlib
import re

d = pathlib.Path(__file__).resolve().parent.parent / "SolarFinder"
page = re.search(r'R"HTML\((.*)\)HTML"', (d / "Page.h").read_text("utf-8"), re.S).group(1).encode("utf-8")
h = 2166136261
for b in page:
    h = ((h ^ b) * 16777619) & 0xFFFFFFFF
gz = gzip.compress(page, 9, mtime=0)
rows = "\n".join(" " + ",".join(map(str, gz[i:i + 32])) + "," for i in range(0, len(gz), 32))
(d / "PageGz.h").write_text(f"""// Page.h compressed: made by tools/pack_page.py, not by hand. Run that after every change to Page.h.
#pragma once
#include "Page.h"
constexpr uint32_t PAGE_GZ_OF = {h}u;  // the page it was made from
static const uint8_t PAGE_GZ[] PROGMEM = {{
{rows}
}};
constexpr uint32_t pageSum(const char* p, size_t n) {{
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 16777619u;
  return h;
}}
#ifndef SFT_SIM
static_assert(pageSum(PAGE_HTML, sizeof(PAGE_HTML) - 1) == PAGE_GZ_OF, "Page.h has changed: run tools/pack_page.py");
#endif
""", "utf-8")
print(f"page {len(page)} bytes, compressed {len(gz)}")
