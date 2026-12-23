#!/usr/bin/env python3
"""Writes tools/ephem_ref.csv: reference positions of the Moon, Venus, Mars, Jupiter and Saturn for test_ephem.cpp.

Uses skyfield with the JPL DE421 ephemeris (covers 1900-2053). Run once on the Mac; the CSV is committed so the test
needs neither. Needs skyfield and de421.bsp, for example in a venv outside the repo:
    python3 -m venv ~/venvs/sky && ~/venvs/sky/bin/pip install skyfield
    ~/venvs/sky/bin/python tools/make_ephem_ref.py /path/to/de421.bsp

Each line: body,unix,lat,lon,ra_app_h,dec_app_deg,ra_j2000_h,dec_j2000_deg
  apparent: topocentric, true equator and equinox of date (what a JNow mount wants)
  J2000:    topocentric astrometric, ICRS (what a mount driver with EquatorialSystem 2 wants)
Dates: about 500 from 2026 to 2040 at odd hours (fixed random seed), each at one of six places round the world.
"""
import random
import sys
from pathlib import Path

from skyfield.api import load, load_file, wgs84

BODIES = [("moon", "moon"), ("venus", "venus"), ("mars", "mars barycenter"),
          ("jupiter", "jupiter barycenter"), ("saturn", "saturn barycenter")]
PLACES = [(51.48, -0.0), (-33.87, 151.21), (39.74, -104.99), (0.0, 30.0), (64.15, -21.94), (-45.0, 170.5)]


def main():
    eph = load_file(sys.argv[1]) if len(sys.argv) > 1 else load("de421.bsp")
    ts = load.timescale()
    earth = eph["earth"]
    rng = random.Random(20261213)
    start = ts.utc(2026, 1, 1).tt
    end = ts.utc(2041, 1, 1).tt
    out = Path(__file__).with_name("ephem_ref.csv")
    n = 500
    with out.open("w") as f:
        f.write("# body,unix,lat,lon,ra_app_h,dec_app_deg,ra_j2000_h,dec_j2000_deg  (skyfield, DE421)\n")
        for i in range(n):
            unix = round((ts.tt_jd(start + (end - start) * (i + rng.random()) / n).utc_datetime().timestamp()))
            t = ts.utc(1970, 1, 1, 0, 0, unix)
            lat, lon = PLACES[i % len(PLACES)]
            obs = earth + wgs84.latlon(lat, lon, elevation_m=0)
            for name, key in BODIES:
                astrometric = obs.at(t).observe(eph[key])
                ra, dec, _ = astrometric.apparent().radec(epoch="date")
                raj, decj, _ = astrometric.radec()
                f.write(f"{name},{unix},{lat},{lon},{ra.hours:.9f},{dec.degrees:.8f},"
                        f"{raj.hours:.9f},{decj.degrees:.8f}\n")
    print(f"wrote {out} ({n} dates x {len(BODIES)} bodies)")


if __name__ == "__main__":
    main()
