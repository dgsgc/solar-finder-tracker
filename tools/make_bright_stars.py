#!/usr/bin/env python3
"""Makes SolarFinder/BrightStars.h from the Yale Bright Star Catalogue, 5th revised edition (Hoffleit & Warren
1991; CDS V/50), for the planet finder: the stars it must not take for a planet.

    python3 make_bright_stars.py ~/venvs/sky-data/bsc5/bsc5.dat [--mag 4.5]

The catalogue file (bsc5.dat, from http://tdc-www.harvard.edu/catalogs/bsc5.dat.gz, 590 kB gzipped) is not kept
in the repo. Kept per star: J2000 RA and Dec (epoch 2000), proper motion (mas/yr; RA already times cos Dec, as in
the catalogue), V magnitude, HR number. Standard library only.
"""
import argparse
import os

HERE = os.path.dirname(os.path.abspath(__file__))


def parse(path, maglim):
    stars = []
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.rstrip("\n").ljust(197)
            if not line[75:77].strip() or not line[102:107].strip():
                continue  # no J2000 position (novae, clusters removed from the catalogue) or no magnitude
            v = float(line[102:107])
            if v > maglim:
                continue
            hr = int(line[0:4])
            ra = (int(line[75:77]) + int(line[77:79]) / 60 + float(line[79:83]) / 3600) * 15
            dec = int(line[84:86]) + int(line[86:88]) / 60 + int(line[88:90]) / 3600
            if line[83] == "-":
                dec = -dec
            pmra = float(line[148:154]) if line[148:154].strip() else 0.0
            pmde = float(line[154:160]) if line[154:160].strip() else 0.0
            name = line[4:14].strip()
            stars.append((hr, ra, dec, round(pmra * 1000), round(pmde * 1000), round(v * 100), name))
    return stars


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bsc5")
    ap.add_argument("--mag", type=float, default=4.5)
    ap.add_argument("--out", default=os.path.join(HERE, "..", "SolarFinder", "BrightStars.h"))
    a = ap.parse_args()
    stars = parse(a.bsc5, a.mag)
    stars.sort(key=lambda s: s[1])  # by RA
    with open(a.out, "w") as f:
        f.write("#pragma once\n")
        f.write(f"// Stars to V {a.mag:.1f} from the Yale Bright Star Catalogue, 5th revised ed. (Hoffleit & Warren 1991,\n")
        f.write("// CDS V/50), sorted by RA. Made by tools/make_bright_stars.py; don't edit by hand.\n")
        f.write("// raDeg, decDeg: J2000, epoch 2000. pmRa (times cos Dec), pmDec: mas/yr. vmag: V x 100. hr: HR number.\n")
        f.write("#include <stdint.h>\n\n")
        f.write("struct BrightStar { float raDeg, decDeg; int16_t pmRa, pmDec, vmag; uint16_t hr; };\n\n")
        f.write(f"constexpr int BRIGHT_STAR_COUNT = {len(stars)};\n")
        f.write("static const BrightStar BRIGHT_STARS[BRIGHT_STAR_COUNT] = {\n")
        for hr, ra, dec, pmra, pmde, v, name in stars:
            f.write(f"  {{{ra:.6f}f, {dec:.6f}f, {pmra}, {pmde}, {v}, {hr}}},  // {name}\n")
        f.write("};\n")
    print(f"{len(stars)} stars to V {a.mag} written to {os.path.normpath(a.out)}")


if __name__ == "__main__":
    main()
