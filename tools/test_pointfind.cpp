// Tests for the planet point finder (SolarFinder/PointFind.cpp) on made-up night frames, run on the Mac:
//   c++ -std=c++17 -O2 -I ../SolarFinder test_pointfind.cpp ../SolarFinder/PointFind.cpp -lz -o /tmp/test_pointfind && /tmp/test_pointfind
//
// Frames 400 x 300: sky glow with a gradient (moonlight from one side), noise (sigma 2 levels), 25 stars of random
// brightness, 15 hot pixels at full scale, points blurred by the lens (Gaussian, sigma 0.6-1.0 px, rendered at
// 8 x 8 samples a pixel). The planet at a random fraction of a pixel near the predicted spot.
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <random>
#include <vector>
#include <zlib.h>
#include "PointFind.h"

static int fails = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) fails++;
}

constexpr int W = 400, H = 300;

struct Frame {
  std::vector<float> f = std::vector<float>(W * H, 0.0f);
  void addPoint(double cx, double cy, double flux, double sig) {
    const int S = 8;
    for (int y = (int)cy - 5; y <= (int)cy + 5; y++)
      for (int x = (int)cx - 5; x <= (int)cx + 5; x++) {
        if (x < 0 || x >= W || y < 0 || y >= H) continue;
        double s = 0;
        for (int a = 0; a < S; a++)
          for (int b = 0; b < S; b++) {
            const double px = x - 0.5 + (b + 0.5) / S - cx, py = y - 0.5 + (a + 0.5) / S - cy;
            s += exp(-(px * px + py * py) / (2 * sig * sig));
          }
        f[y * W + x] += (float)(flux * s / (S * S) / (2 * M_PI * sig * sig));
      }
  }
  std::vector<uint8_t> image(std::mt19937& rng, double glow0, double glow1) {
    std::normal_distribution<double> noise(0, 2.0);
    std::vector<uint8_t> img(W * H);
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        const double v = glow0 + (glow1 - glow0) * x / (W - 1) + f[y * W + x] + noise(rng);
        img[y * W + x] = (uint8_t)fmax(0, fmin(255, round(v)));
      }
    return img;
  }
};

int main() {
  std::mt19937 rng(20261213);
  std::uniform_real_distribution<double> uni(0, 1);

  // 1. Centre accuracy against how bright the planet is (flux in levels summed over the point; peak about flux/6).
  printf("      planet flux | found | centre error worst  rms (px) | snr\n");
  const double fluxes[] = {60, 120, 250, 500, 1000, 1400};
  double worstBright = 0;
  int missedBright = 0;
  for (double F : fluxes) {
    double worst = 0, ss = 0, snr = 0;
    int found = 0, n = 0;
    for (int k = 0; k < 40; k++) {
      Frame fr;
      const double sig = 0.6 + 0.4 * uni(rng);
      const double px = 150 + 100 * uni(rng), py = 100 + 100 * uni(rng);
      fr.addPoint(px, py, F, sig);
      std::vector<uint8_t> img = fr.image(rng, 18, 40);
      PointFindResult r = findPoint(img.data(), W, H, (float)(px + 20 * (uni(rng) - 0.5)), (float)(py + 20 * (uni(rng) - 0.5)), 80);
      n++;
      if (r.found && hypot(r.x - px, r.y - py) < 3) {
        found++;
        const double e = hypot(r.x - px, r.y - py);
        worst = fmax(worst, e);
        ss += e * e;
        snr += r.snr;
      }
    }
    printf("      %10.0f  | %2d/%d | %18.3f %6.3f        | %.0f\n", F, found, n, worst, sqrt(ss / fmax(1, found)), snr / fmax(1, found));
    if (F >= 250) { worstBright = fmax(worstBright, worst); missedBright += n - found; }
  }
  check(missedBright == 0, "planet found every time from flux 250 (signal to noise about 25)");
  check(worstBright < 0.15, "centre within 0.15 px from flux 250");

  // 2. A crowded frame: stars (some brighter than the planet), hot pixels, gradient. With the stars' positions
  //    given (as from the bright-star list), the planet is picked; hot pixels never are.
  int right = 0, rightNoList = 0, hotPicked = 0;
  const int N = 60;
  for (int k = 0; k < N; k++) {
    Frame fr;
    const double px = 120 + 160 * uni(rng), py = 80 + 140 * uni(rng);
    fr.addPoint(px, py, 800, 0.8);
    std::vector<float> stars;
    for (int s = 0; s < 25; s++) {
      double sx, sy;
      do { sx = 10 + 380 * uni(rng); sy = 10 + 280 * uni(rng); } while (hypot(sx - px, sy - py) < 6);
      const double F = s < 2 ? 1500 + 1000 * uni(rng) : 60 + 500 * uni(rng);  // two brighter than the planet
      fr.addPoint(sx, sy, F, 0.6 + 0.4 * uni(rng));
      stars.push_back((float)(sx + 0.8 * (uni(rng) - 0.5)));  // the list's positions are good to about a pixel
      stars.push_back((float)(sy + 0.8 * (uni(rng) - 0.5)));
    }
    std::vector<uint8_t> img = fr.image(rng, 25, 60);
    std::vector<std::pair<int, int>> hot;
    for (int s = 0; s < 15; s++) {
      const int hx = 5 + (int)(390 * uni(rng)), hy = 5 + (int)(290 * uni(rng));
      img[hy * W + hx] = 255;
      hot.push_back({hx, hy});
    }
    PointFindResult r = findPoint(img.data(), W, H, (float)px + 15, (float)py - 10, 120, stars.data(), (int)stars.size() / 2);
    if (r.found && hypot(r.x - px, r.y - py) < 1) right++;
    for (auto& hp : hot)
      if (r.found && hypot(r.x - hp.first, r.y - hp.second) < 1.5) hotPicked++;
    // Without the star list it takes the brightest point in the window, which may be a bright star.
    PointFindResult r2 = findPoint(img.data(), W, H, (float)px + 15, (float)py - 10, 120);
    if (r2.found && hypot(r2.x - px, r2.y - py) < 1) rightNoList++;
  }
  printf("      crowded frames: planet picked %d/%d with the star list, %d/%d without; hot pixel picked %d times\n", right, N,
         rightNoList, N, hotPicked);
  check(right == N, "crowded frames, star list given: the planet every time");
  check(hotPicked == 0, "a hot pixel is never taken for the planet");

  // 3. Nothing there: noise, glow and hot pixels only.
  int falseFinds = 0;
  for (int k = 0; k < 30; k++) {
    Frame fr;
    std::vector<uint8_t> img = fr.image(rng, 20, 70);
    for (int s = 0; s < 15; s++) img[(5 + (int)(290 * uni(rng))) * W + 5 + (int)(390 * uni(rng))] = 255;
    for (int s = 0; s < 3; s++) {  // and pairs side by side
      const int hx = 5 + (int)(390 * uni(rng)), hy = 5 + (int)(290 * uni(rng));
      img[hy * W + hx] = img[(hy + (s == 1)) * W + hx + (s != 1)] = 250;
    }
    PointFindResult r = findPoint(img.data(), W, H, 200, 150, 150);
    if (r.found) falseFinds++;
  }
  check(falseFinds == 0, "empty sky with hot pixels, some in pairs: nothing found (30 frames)");

  // 4. A big glow (the Moon or a lit cloud edge) in the window is not a point.
  {
    Frame fr;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (hypot(x - 100, y - 100) < 16) fr.f[y * W + x] += 180;
    fr.addPoint(260, 180, 600, 0.8);
    std::vector<uint8_t> img = fr.image(rng, 20, 30);
    PointFindResult r = findPoint(img.data(), W, H, 200, 150, 150);
    check(r.found && hypot(r.x - 260, r.y - 180) < 1 && r.glows >= 1, "a Moon-sized glow is left out, the planet found");
  }

  // 5. pickByStars: no star list given to findPoint, only the stars' offsets from the planet (as the calibration
  //    gives them, 0.5 px off): a star brighter than the planet sits 6-12 px beside it, two more elsewhere.
  {
    int right = 0, rightOne = 0;
    const int N = 60;
    for (int k = 0; k < N; k++) {
      Frame fr;
      const double px = 120 + 160 * uni(rng), py = 80 + 140 * uni(rng);
      fr.addPoint(px, py, 700, 0.8);
      std::vector<float> off;
      for (int s = 0; s < 12; s++) {
        double sx, sy;
        if (s == 0) { const double a = 2 * M_PI * uni(rng), d = 6 + 6 * uni(rng); sx = px + d * cos(a); sy = py + d * sin(a); }
        else do { sx = 10 + 380 * uni(rng); sy = 10 + 280 * uni(rng); } while (hypot(sx - px, sy - py) < 8);
        fr.addPoint(sx, sy, s < 3 ? 1200 + 800 * uni(rng) : 150 + 400 * uni(rng), 0.8);
        off.push_back((float)(sx - px + (uni(rng) - 0.5))); off.push_back((float)(sy - py + (uni(rng) - 0.5)));
      }
      std::vector<uint8_t> img = fr.image(rng, 25, 50);
      PointFindResult r = findPoint(img.data(), W, H, W / 2.0f, H / 2.0f, 160);
      int i = pickByStars(r, off.data(), (int)off.size() / 2, W, H);
      if (i >= 0 && hypot(r.points[i].x - px, r.points[i].y - py) < 1) right++;
      i = pickByStars(r, off.data(), 1, W, H);  // only the bright star beside it is known
      if (i >= 0 && hypot(r.points[i].x - px, r.points[i].y - py) < 1) rightOne++;
    }
    printf("      planet picked by star offsets: %d/%d with 12 stars known, %d/%d with only the bright one beside it\n", right, N,
           rightOne, N);
    check(right == N && rightOne == N, "pickByStars: the planet every time, a brighter star beside it or not");
  }

  // 6. A real frame: Jupiter on a black sky, 26 Dec 2026. Six pixels in ten are 0, which once overflowed the noise's
  //    counter, and Jupiter was "lost". Made-up frames all have some glow, so they never showed it.
  {
    std::vector<uint8_t> f(800 * 600);
    char head[16] = "";
    gzFile z = gzopen("testdata/jupiter-black-sky.pgm.gz", "rb");
    const bool read = z && gzread(z, head, 15) == 15 && !strncmp(head, "P5\n800 600\n255\n", 15) && gzread(z, f.data(), 480000) == 480000;
    if (z) gzclose(z);
    check(read, "the real frame is there (run this from tools/)");
    if (read) {
      const PointFindResult r = findPoint(f.data(), 800, 600, 400, 300, 400);
      printf("      real frame: at %.1f, %.1f, noise %.2f, %d points\n", r.x, r.y, r.noise, r.nPoints);
      check(r.found && hypot(r.x - 398, r.y - 298) < 1.5, "real black sky: Jupiter found");
    }
  }

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
