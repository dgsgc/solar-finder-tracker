#!/usr/bin/env python3
"""Works out a lens's real field of view and focal length from the finder's live view.

Put something of known width square-on to the finder (a door, a ruler on the wall), measure its width
and its distance from the lens, and read how many pixels wide it is in the 320 x 240 picture:
    python3 fov.py --width 0.80 --distance 3.0 --px 104 [--sensor ov5640]
Prints the field of view and the "Lens focal length" value to put in the finder's settings, so the
expected sun size and the arcsec-per-pixel figures are right for that lens.
"""
import argparse
import math

ap = argparse.ArgumentParser()
ap.add_argument("--width", type=float, required=True, help="object width, metres")
ap.add_argument("--distance", type=float, required=True, help="object distance from the lens, metres")
ap.add_argument("--px", type=float, required=True, help="object width in the 320 px wide picture")
ap.add_argument("--sensor", choices=["ov2640", "ov5640"], default="ov2640")
ap.add_argument("--frame", type=int, default=320, help="picture width in px (320 on the current board)")
a = ap.parse_args()

sensor_mm = {"ov2640": 3.52, "ov5640": 3.63}[a.sensor]
angle = 2 * math.atan(a.width / 2 / a.distance)          # radians across the object
rad_px = angle / a.px
pix_mm = sensor_mm / a.frame
focal = pix_mm / rad_px
fov_w = 2 * math.degrees(math.atan(sensor_mm / 2 / focal))
fov_h = 2 * math.degrees(math.atan(sensor_mm * 0.75 / 2 / focal))
sun_px = math.radians(0.533) / rad_px
print(f"focal length     {focal:.2f} mm  (put this in the finder's Lens focal length setting)")
print(f"field of view    {fov_w:.1f} x {fov_h:.1f} deg")
print(f"per pixel        {math.degrees(rad_px) * 60:.2f} arcmin at {a.frame} px wide")
for w in (a.frame, 640, 1280):
    print(f"sun at {w:4d} px  {sun_px * w / a.frame:.1f} px across")
