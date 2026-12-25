#!/usr/bin/env python3
"""First-boot checks for the finder on a new board (the ESP32-S3), over its WiFi.

Join the finder's WiFi (SolarFinder) on the Mac first, then:
    python3 s3_check.py                 # board, camera, memory, every frame size, live view speed
    python3 s3_check.py --relays        # also clicks each relay for 2 s in turn (finder must be stopped)
    python3 s3_check.py --host 192.168.4.1 --seconds 10
It only reads, apart from trying each frame size (put back as it was at the end) and, with --relays,
the relay test pulses. Nothing here moves the mount unless the guide lead is plugged in: unplug it.

"""
import argparse
import json
import sys
import time
import urllib.request

ap = argparse.ArgumentParser()
ap.add_argument("--host", default="192.168.4.1")
ap.add_argument("--seconds", type=float, default=6, help="how long to time each frame size")
ap.add_argument("--relays", action="store_true", help="click RA+, RA-, DEC+, DEC- for 2 s each")
a = ap.parse_args()
BASE = f"http://{a.host}"
fails = []


def get(path, timeout=10, post=False):  # commands must be POSTs (WebGuard.h)
    with urllib.request.urlopen(BASE + path, data=b"" if post else None, timeout=timeout) as r:
        return r.read()


def status():
    return json.loads(get("/status"))


def check(ok, what):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        fails.append(what)


def wait_frame_size(w, h, limit=15):
    end = time.time() + limit
    while time.time() < end:
        try:
            s = status()
            if s["w"] == w and s["h"] == h and s["camOk"]:
                return s
        except OSError:
            pass
        time.sleep(0.5)
    return None


try:
    s = status()
except OSError as e:
    sys.exit(f"Can't reach {BASE}: {e}\nJoin the finder's WiFi first.")

print(f"Board {s.get('board')}  firmware {s.get('fw')}  camera {s.get('sensor')}")
check(s.get("board", "").lower().find("s3") >= 0, "board reports itself as the S3 build")
check(s.get("psram") is True, "PSRAM found")
check(s.get("camOk") is True, "camera started" + ("" if s.get("camOk") else f" ({s.get('hint')})"))
check(s.get("camCore") is True, "camera runs on its own core")
check(s.get("heap", 0) > 60000, f"free memory {s.get('heap')} bytes (want > 60 000)")
check(s.get("largest", 0) > 30000, f"largest free block {s.get('largest')} bytes (want > 30 000)")
sizes = s.get("frameSizes", [])
check(len(sizes) > 1, f"frame sizes offered: {', '.join(sizes)}")
start_idx = s.get("frameSize", 0)

print("\nFrame sizes (live view as the phone sees it):")
print(f"  {'size':<11}{'camera fps':>11}{'snap ms':>9}{'snap KB':>9}{'heap':>9}")
for i, name in enumerate(sizes):
    w, h = (int(v) for v in name.split("x"))
    get(f"/set?frame={i}", post=True)
    s1 = wait_frame_size(w, h) if w else status()
    if not s1:
        check(False, f"{name}: camera didn't come back")
        continue
    f0, t0 = s1["frame"], time.time()
    snaps, snap_ms, snap_kb = 0, 0.0, 0.0
    while time.time() - t0 < a.seconds:
        t = time.time()
        try:
            n = len(get("/snap.jpg"))
            snaps += 1
            snap_ms += (time.time() - t) * 1000
            snap_kb += n / 1024
        except OSError:
            pass
    s2 = status()
    fps = (s2["frame"] - f0) / (time.time() - t0)
    print(f"  {name:<11}{fps:>11.1f}{snap_ms / max(1, snaps):>9.0f}{snap_kb / max(1, snaps):>9.0f}{s2['heap']:>9}")
    check(fps >= 2, f"{name}: camera at least 2 frames/s")
    check(snaps > 0, f"{name}: live view picture loads")
    check(s2["camOk"] and s2["largest"] > 20000, f"{name}: camera still fine, memory not fragmented")

get(f"/set?frame={start_idx}", post=True)
print(f"\nFrame size put back to {sizes[start_idx] if start_idx < len(sizes) else start_idx}.")

if a.relays:
    s = status()
    if s["mode"] != "IDLE":
        check(False, "relay test: finder isn't stopped (press STOP first)")
    else:
        print("\nRelay test: listen for each click, or meter COM to NO with the continuity beeper.")
        for d, name in enumerate(["RA+", "RA-", "DEC+", "DEC-"]):
            input(f"  Enter to click {name} for 2 s (should be terminal {[4, 1, 3, 2][d]} on the RJ12 breakout) ")
            get(f"/cmd?do=pulse&dir={d}&ms=2000", post=True)
            time.sleep(2.3)
            last = status()["log"][-1] if status()["log"] else ""
            print("   ", last)
            check(last.endswith(": OK"), f"{name} pulse accepted")

print()
if fails:
    print(f"{len(fails)} check(s) failed:")
    for f in fails:
        print("  -", f)
    sys.exit(1)
print("All checks passed.")
