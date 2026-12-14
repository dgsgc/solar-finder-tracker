// What a sub from the main camera shows: the Sun, part of it, or nothing (MainCam.ino reads the sub).
// The sub is never stored whole: its pixels are added into a coarse grid as they arrive, and the grid
// is what gets looked at. Plain C++, so the Mac simulator runs the same code.
#pragma once
#include <stdint.h>

constexpr int MV_GRID = 160;  // the grid's longer side, in cells

struct MainGrid {
  int w = 0, h = 0;        // the sub's size (px)
  int gw = 0, gh = 0;      // grid size (cells)
  int bs = 1;              // cell size (px)
  uint32_t* sum = nullptr; // gw * gh sums of pixel values
  int x = 0, y = 0;        // the next pixel
  int col = 0, colIn = 0;  // its cell column, and how far into it
  uint32_t* rowp = nullptr;
  bool begin(int w, int h);  // false: out of memory
  void end();
  inline void add(uint16_t v) {
    if (y >= h) return;
    rowp[col] += v;
    if (++colIn == bs) { colIn = 0; ++col; }
    if (++x == w) {
      x = 0; col = 0; colIn = 0;
      if (++y < h) rowp = sum + (y / bs) * gw;
    }
  }
  bool full() const { return y >= h; }
  float cell(int i, int j) const;  // mean pixel value of a cell
};

// The main camera check's state (MainCam.ino).
enum class McSt : uint8_t { OFF, HOLD, SUB, DONE, FAIL, FRAME };

enum class MainKind : uint8_t { NONE, DARK, FILLED, DISC, PARTIAL };

struct MainView {
  MainKind kind = MainKind::NONE;
  float cx = 0, cy = 0;  // the disc's centre in the sub (px); may be outside it for PARTIAL
  float r = 0;           // the disc's radius (px); 0: not known (FILLED, or too little edge to fit)
  float lo = 0, hi = 0, med = 0;  // levels: darkest 5 %, brightest 1 %, middle
  int sunCells = 0, edgePts = 0;
  const char* why = "";
};

// darkRef: the middle level of a sub known to have no Sun in it (0: none seen yet).
// bright: the level the Sun's surface is over (0: MV_BRIGHT, for linear 16-bit subs). For the ASIAIR's thumbnails
// (8-bit, already stretched) it's MV_THUMB_BRIGHT, and nothing under it counts as the Sun: a thumbnail's
// stretch lifts a dark picture's noise and glows, so "brightest part" alone isn't enough.
constexpr float MV_THUMB_BRIGHT = 200 * 256;  // a guess until the first real Sun thumbnails (Sun day run sheet)
MainView mainAnalyse(const MainGrid& g, float darkRef, float bright = 0);
const char* mainKindName(MainKind k);
