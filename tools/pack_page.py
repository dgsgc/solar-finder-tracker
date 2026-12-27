#!/usr/bin/env python3
"""Compresses the web page (SolarFinder/Page.h) into PageGz.h. Run it after every change to it:
    python3 tools/pack_page.py
The build stops with a reminder if the two don't match.
"""
import gzip
import pathlib
import re

d = pathlib.Path(__file__).resolve().parent.parent / "SolarFinder"


def pack(src, out, var, name):
    page = re.search(r'R"HTML\((.*?)\)HTML"', (d / src).read_text("utf-8"), re.S).group(1).encode("utf-8")
    h = 2166136261
    for b in page:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    gz = gzip.compress(page, 9, mtime=0)
    rows = "\n".join(" " + ",".join(map(str, gz[i:i + 32])) + "," for i in range(0, len(gz), 32))
    shared = """constexpr uint32_t pageSum(const char* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 16777619u;
  return h;
}
""" if name == "PAGE" else '#include "PageGz.h"  // pageSum()\n'
    (d / out).write_text(f"""// {src} compressed: made by tools/pack_page.py, not by hand. Run that after every change to {src}.
#pragma once
#include "{src}"
constexpr uint32_t {name}_GZ_OF = {h}u;  // the page it was made from
static const uint8_t {name}_GZ[] PROGMEM = {{
{rows}
}};
{shared}#ifndef SFT_SIM
static_assert(pageSum({var}, sizeof({var}) - 1) == {name}_GZ_OF, "{src} has changed: run tools/pack_page.py");
#endif
""", "utf-8")
    demo = d.parent / "app/ios/SFT/DemoPage.html"  # the app's demo shows the same page (DemoFinder.swift)
    if name == "PAGE" and demo.exists():
        demo.write_bytes(page)
    print(f"{src}: page {len(page)} bytes, compressed {len(gz)}")


pack("Page.h", "PageGz.h", "PAGE_HTML", "PAGE")
