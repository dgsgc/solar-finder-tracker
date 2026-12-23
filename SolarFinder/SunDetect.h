#pragma once
#include <Arduino.h>

// Finds the solar disk in an 8-bit grayscale frame.
//
// 1. Background = median pixel. Peak = brightest 4x4 block mean (ignores single hot pixels).
// 2. Threshold halfway between background and peak.
// 3. Weighted centroid of above-threshold pixels in a window around the brightest block.
// 4. Sanity checks: contrast, area vs the expected disk size, roundness, and no other
//    bright areas elsewhere in the frame (reflections, glare, an unfiltered gap).
struct SunResult {
  bool found = false;
  bool partial = false;     // disk touches the frame edge: direction is right, centroid is biased inward
  float x = 0, y = 0;       // centroid, pixel coordinates
  float diamPx = 0;         // equivalent diameter from the area
  int area = 0;
  uint8_t bg = 0, peak = 0, thr = 0;
  const char* reason = "";  // why it was rejected (when !found)
  // Something in front of the disc (branches, a wire, a cloud's edge; real Sun, 22 Dec 2026: a branch moved the centre
  // by 6' unnoticed). x, y and diamPx are then the circle fitted to the edge that still shows, if enough of it does (sure).
  bool covered = false;
  bool sure = true;         // false: covered, and too little edge to know the centre. Don't steer by it.
};

constexpr const char* SUN_COVERED = "something is in front of the sun";
constexpr int SUN_MIN_CONTRAST = 30;

SunResult detectSun(const uint8_t* img, int w, int h, float expectedDiamPx);
