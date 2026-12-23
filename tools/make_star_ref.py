#!/usr/bin/env python3
"""Reference star places for tools/test_stars.cpp, from skyfield with JPL DE421, for 130 of the stars in
SolarFinder/BrightStars.h (read from the header, so both sides use the same catalogue numbers).

    ~/venvs/sky/bin/python make_star_ref.py ~/venvs/sky-data/de421.bsp

Writes tools/star_ref.csv: index, unix time, J2000 RA (h), J2000 Dec, apparent-of-date RA (h), Dec. Geocentric:
for stars the observer's place changes nothing measurable. Stars spread over the sky (the catalogue is by RA;
every 7th star: 130), each at 25 random dates 2026-2040.
"""
import os
import random
import re
import sys

from skyfield.api import Loader, Star

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    eph_path = sys.argv[1]
    hdr = open(os.path.join(HERE, "..", "SolarFinder", "BrightStars.h")).read()
    rows = re.findall(r"\{([-\d.]+)f, ([-\d.]+)f, (-?\d+), (-?\d+), (-?\d+), (\d+)\}", hdr)
    load = Loader(os.path.dirname(eph_path))
    ts = load.timescale(builtin=True)
    eph = load(os.path.basename(eph_path))
    earth = eph["earth"]
    rng = random.Random(20261213)
    step = max(1, len(rows) // 120)
    t0, t1 = 1767225600, 2240611200  # 2026-01-01 .. 2041-01-01
    out = open(os.path.join(HERE, "star_ref.csv"), "w")
    out.write("index,unix,ra2000_h,dec2000,ra_app_h,dec_app\n")
    n = 0
    for i in range(0, len(rows), step):
        ra, dec, pmra, pmde = float(rows[i][0]), float(rows[i][1]), int(rows[i][2]), int(rows[i][3])
        star = Star(ra_hours=ra / 15.0, dec_degrees=dec, ra_mas_per_year=pmra, dec_mas_per_year=pmde)
        for _ in range(25):
            u = rng.uniform(t0, t1)
            t = ts.ut1_jd(u / 86400.0 + 2440587.5)  # the firmware's clock is UTC; UT1-UTC (<1 s) is ignored
            obs = earth.at(t).observe(star)
            r2, d2, _ = obs.radec()
            ra_, da_, _ = obs.apparent().radec(epoch="date")
            out.write(f"{i},{u:.1f},{r2.hours:.9f},{d2.degrees:.8f},{ra_.hours:.9f},{da_.degrees:.8f}\n")
            n += 1
    print(f"{n} rows written to star_ref.csv")


if __name__ == "__main__":
    main()
