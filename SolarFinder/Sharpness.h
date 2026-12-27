#pragma once
// The Focus check's number: how steep the edges are over 4 pixels (0 to 510). A sharp edge gives a high value, a blurred
// glow a low one. Only meaningful compared with itself while turning the lens. Plain C++; tools/test_sharpness.cpp tests it.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

inline int edgeSteep(const uint8_t* p, int w) { return abs(p[2] - p[-2]) + abs(p[2 * w] - p[-2 * w]); }

// The steepest `top` thousandths of the edges in a box, looking at every `step`th pixel.
inline int sharpIn(const uint8_t* img, int w, int h, int x0, int y0, int x1, int y1, int step, int top) {
  static uint32_t hist[511];
  memset(hist, 0, sizeof(hist));
  if (x0 < 2) x0 = 2;
  if (y0 < 2) y0 = 2;
  if (x1 > w - 2) x1 = w - 2;
  if (y1 > h - 2) y1 = h - 2;
  uint32_t n = 0, acc = 0;
  for (int y = y0; y < y1; y += step)
    for (int x = x0; x < x1; x += step) { hist[edgeSteep(img + y * w + x, w)]++; n++; }
  if (!n) return 0;
  const uint32_t lim = n - n * top / 1000;
  for (int g = 0; g < 511; g++) { acc += hist[g]; if (acc >= lim) return g; }
  return 510;
}

// The whole picture, on a grid, so a big frame costs about the same as a small one. A distant roof or tree by day.
inline int sharpFrame(const uint8_t* img, int w, int h) {
  return sharpIn(img, w, h, 2, 2, w - 2, h - 2, w / 160 > 2 ? w / 160 : 2, 5);
}

// Round the Sun or Moon, every pixel. They fill well under 1% of the picture, so on the first night on the Moon
// (26 Dec 2026) the whole-picture number read the sky and never changed while its edge got 40% steeper.
inline int sharpDisc(const uint8_t* img, int w, int h, float cx, float cy, float diam) {
  const int r = (int)(diam / 2) + 8;
  return sharpIn(img, w, h, (int)cx - r, (int)cy - r, (int)cx + r + 1, (int)cy + r + 1, 1, 50);
}
