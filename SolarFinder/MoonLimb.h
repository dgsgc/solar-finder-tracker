#pragma once
// Finds the centre of the Moon's whole disc from a partly lit Moon, for the Moon add-on.
// The middle of the bright area is not the Moon's centre (a crescent's middle is near its edge), so this fits a
// circle to the lit limb, which is always a half circle from cusp to cusp, and leaves out the terminator.
// Plain C++ (no Arduino); tools/test_moonlimb.cpp tests it on made-up frames of every phase and angle.
// Not used by the Sun mode (SunDetect.cpp stays as it is).
//
// 1. Background = median, peak = brightest 4x4 block, threshold halfway; the bright area round the peak.
// 2. Edge points along rows and columns, each where the brightness falls to half the nearby lit level (to a
//    fraction of a pixel), keeping the row or column that crosses the edge most squarely.
// 3. A robust circle fit (random samples of three points): the circle that most edge points lie on, with none
//    outside it and a radius near the expected one. The terminator lies inside the circle, so it is left out.
// 4. A least-squares fit on the points on that circle. With the expected diameter given, the radius is held to
//    it when the free fit strays (a thin crescent's short, blurred arc fixes the radius poorly).
#include <stdint.h>

struct MoonLimbResult {
  bool found = false;
  float x = 0, y = 0;     // centre of the whole disc, pixel coordinates
  float r = 0;            // radius, pixels
  bool radiusHeld = false;  // r was held to the expected radius
  float litX = 0, litY = 0;  // middle of the bright area (what a plain centroid would give)
  float rmsPx = 0;        // scatter of the limb points about the circle
  int edgePoints = 0, limbPoints = 0;
  uint8_t bg = 0, peak = 0;
  const char* reason = "";  // why nothing was found (when !found)
};

// expectedDiamPx: the Moon's diameter in pixels from its distance and the lens (0 if unknown: radius left free).
MoonLimbResult fitMoonLimb(const uint8_t* img, int w, int h, float expectedDiamPx);
