#!/usr/bin/env python3
"""Draws the finder's Home Screen icon (the page's own logo) and writes it to SolarFinder/IconPng.h. Needs Pillow.
    python3 tools/make_icon.py
    python3 tools/make_icon.py --app FILE.png   the same at 1024 px, for the phone app
"""
import io
import math
import pathlib
import sys
from PIL import Image, ImageDraw

APP = sys.argv[2] if sys.argv[1:2] == ["--app"] else None
N, S = (1024, 3) if APP else (180, 8)  # the size iPhones ask for; drawn 8 times larger and shrunk
K = N * S * 0.70 / 32              # the logo's 32 units over 70% of the icon, clear of the rounded corners
O = N * S * 0.15
BG, FG = (23, 27, 33), (242, 128, 46)  # the tools' shared panel shade, #171b21
im = Image.new("RGB", (N * S, N * S), BG)
d = ImageDraw.Draw(im)


def line(pts, w):
    p = [(O + x * K, O + y * K) for x, y in pts]
    r = w * K / 2
    for (x0, y0), (x1, y1) in zip(p, p[1:]):  # dots along each line: Pillow's own thick lines have lumpy ends
        n = max(1, round(math.hypot(x1 - x0, y1 - y0)))
        for i in range(n + 1):
            x, y = x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n
            d.ellipse((x - r, y - r, x + r, y + r), fill=FG)


def arc(cx, cy, r, a0, a1):
    return [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))) for a in range(a0, a1 + 1, 3)]


line([(3, 10)] + arc(5, 5, 2, 180, 270) + [(10, 3)], 2.6)
line([(22, 3)] + arc(27, 5, 2, 270, 360) + [(29, 10)], 2.6)
line([(29, 22)] + arc(27, 27, 2, 0, 90) + [(22, 29)], 2.6)
line([(10, 29)] + arc(5, 27, 2, 90, 180) + [(3, 22)], 2.6)
# Half Sun, half Moon, all in the accent like the other tools' icons: rays on the Sun's side, craters cut out of the Moon's
R = 6.2
box = [O + (16 - R) * K, O + (16 - R) * K, O + (16 + R) * K, O + (16 + R) * K]
d.pieslice(box, 90, 270, fill=FG)
d.pieslice(box, 270, 90, fill=FG)
for x, y, r in ((18.3, 13.6, 1.05), (19.6, 17.2, .75), (17.7, 19.2, .85)):
    d.ellipse((O + (x - r) * K, O + (y - r) * K, O + (x + r) * K, O + (y + r) * K), fill=BG)
for a in (112, 146, 180, 214, 248):
    c, q = math.cos(math.radians(a)), math.sin(math.radians(a))
    line([(16 + 8.3 * c, 16 + 8.3 * q), (16 + 9.6 * c, 16 + 9.6 * q)], 1.7)
d.line([(O + 16 * K, O + (16 - R) * K), (O + 16 * K, O + (16 + R) * K)], fill=BG, width=round(.7 * K))
im = im.resize((N, N), Image.LANCZOS)
if APP:
    im.save(APP, "PNG", optimize=True)
    sys.exit()
im = im.quantize(24)
b = io.BytesIO()
im.save(b, "PNG", optimize=True)
b = b.getvalue()
rows = "\n".join(" " + ",".join(map(str, b[i:i + 32])) + "," for i in range(0, len(b), 32))
out = pathlib.Path(__file__).resolve().parent.parent / "SolarFinder" / "IconPng.h"
out.write_text(f"// The Home Screen icon: made by tools/make_icon.py, not by hand.\n#pragma once\nstatic const uint8_t ICON_PNG[] PROGMEM = {{\n{rows}\n}};\n", "utf-8")
print(f"icon {len(b)} bytes")
if sys.argv[1:]:
    pathlib.Path(sys.argv[1]).write_bytes(b)
