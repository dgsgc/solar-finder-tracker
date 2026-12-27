#pragma once
// Finds a planet in a night frame for the planet add-on: the brightest point near where it
// should be, its centre to a fraction of a pixel. At the 16 mm lens's ~1' a pixel a planet is a point, as a star is.
// Plain C++ (no Arduino); tools/test_pointfind.cpp tests it on made-up night frames. Not used by the firmware yet.
//
// 1. In a window round the predicted spot: the background from medians of 16 x 16 tiles (smoothly joined, so sky
//    glow, moonlight or a gradient doesn't count as a source) and the noise from the spread of what is left.
// 2. Points: groups of pixels more than 5 noise above the background. Hot pixels, alone or a few together (no light
//    in the pixels round them, as a real point always has through the lens) and big glows (more than maxArea pixels) are left out.
// 3. The centre of each: weighted by brightness over a 5 x 5 box round its brightest pixel.
// 4. The planet: the brightest point that isn't a known star (positions given in pixels, from a bright-star list
//    and the calibration), or simply the brightest if no stars are given.
#include <stdint.h>

struct PointSource {
  float x = 0, y = 0;   // centre, pixels
  float flux = 0;       // light above the background in the 5 x 5 box
  float peak = 0;       // brightest pixel above the background
  int area = 0;         // pixels above the threshold
  bool star = false;    // matched a known star
};

constexpr int POINT_MAX = 16;  // points kept, brightest first

struct PointFindResult {
  bool found = false;
  float x = 0, y = 0;   // the planet (the chosen point)
  float flux = 0, snr = 0;
  int chosen = -1;      // index in points[]
  int nPoints = 0;
  PointSource points[POINT_MAX];
  float bg = 0, noise = 0;  // median background and noise (levels) in the window
  int hotPixels = 0, glows = 0;  // left out
  const char* reason = "";
};

// Window: centre (cx, cy), half-size radius (up to 400 px: the whole frame), clipped to the frame. starXY: nStars pairs of predicted
// star positions (may be null); a point within starTolPx of one is taken as that star. maxArea: bigger groups are
// glows, not points.
PointFindResult findPoint(const uint8_t* img, int w, int h, float cx, float cy, int radius, const float* starXY = nullptr,
                          int nStars = 0, float starTolPx = 3.0f, int maxArea = 60);

// Which point is the planet, from where the known stars should be relative to it: offXY holds nStars pairs of
// pixel offsets (star minus planet, from the calibration: StarPos.h places through the finder's east and north
// vectors). Each point is tried as the planet, and wins by how many of its predicted stars (those inside the
// w x h frame) land on another point within tolPx; ties go to the tighter fit, and with no stars in view the
// brightest wins. A bright star
// beside the planet loses: taken as the planet, the other stars land where nothing is. -1 if there are no points.
int pickByStars(const PointFindResult& r, const float* offXY, int nStars, int w, int h, float tolPx = 3.0f,
                int* matched = nullptr);
