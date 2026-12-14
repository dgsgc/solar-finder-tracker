#!/usr/bin/env python3
"""A pretend ASIAIR (its mount commands on port 4400), for bench-testing the solar finder's ASIAIR mode
without an ASIAIR or a mount.

Run it on the Mac while the Mac is on the same WiFi network as the finder (the finder's own network
works: join SolarFinder, then run this), and type the Mac's address as the finder's ASIAIR address:
    python3 asiair_sim.py [--lat 51.5] [--lon -0.1] [--guiding] [--no-site] [--goto-fault]
Then on the finder's page choose ASIAIR, press Test, or Find the Sun.

It answers the commands the finder sends (one JSON line each), mixes in
PHD2-style events as the real port does, and prints every request. Slews take 3 s; scope_move runs
until scope_move ["none"]. Nothing moves, of course: the finder will search and give up, unless a lamp
is in view. The real ASIAIR's replies may differ: this follows the air-control toolkit's notes.
Standard library only. Also handy for trying tools/asiair_4400_test.py:
    python3 asiair_4400_test.py --host 127.0.0.1 info
"""
import argparse
import functools
import json
import socket
import threading
import time
from datetime import datetime, timezone

ap = argparse.ArgumentParser()
ap.add_argument("--lat", type=float, default=51.5)
ap.add_argument("--lon", type=float, default=-0.1)
ap.add_argument("--port", type=int, default=4400)
ap.add_argument("--guiding", action="store_true", help="say the ASIAIR is guiding (the finder must refuse)")
ap.add_argument("--no-site", action="store_true", help="site 0, 0 (as after an ASIAIR restart)")
ap.add_argument("--utc", help="pretend clock start, e.g. 2026-12-09T12:00:00 (a daytime Sun for night tests); it runs on from there")
ap.add_argument("--goto-fault", action="store_true", help="refuse every scope_goto with code 300")
args = ap.parse_args()
from datetime import timedelta
CLOCK_SHIFT = (datetime.fromisoformat(args.utc).replace(tzinfo=timezone.utc) - datetime.now(timezone.utc)) if args.utc else timedelta(0)

print = functools.partial(print, flush=True)
lock = threading.Lock()
m = dict(ra=0.0, dec=90.0, ra0=0.0, dec0=90.0, slew_end=0.0, move="none", move_since=0.0, slew_idx=4, tracking=False, track_mode="Sidereal")


def reply(method, rid, result=0, code=0, error=None):
    r = {"jsonrpc": "2.0", "Timestamp": f"{time.time():.3f}", "method": method, "result": result, "code": code, "id": rid}
    if error:
        r["error"] = error
    return json.dumps(r) + "\r\n"


def lst_hours(now):
    n = now / 86400.0 + 2440587.5 - 2451545.0
    return ((280.46061837 + 360.98564736629 * n + args.lon) % 360) / 15.0


def pointing(now):
    """Where the mount points: mid-slew it moves from the old position to the new over 3 s."""
    if now >= m["slew_end"]:
        return m["ra"], m["dec"]
    f = 1 - (m["slew_end"] - now) / 3.0
    dra = (m["ra"] - m["ra0"] + 12) % 24 - 12
    return (m["ra0"] + f * dra) % 24, m["dec0"] + f * (m["dec"] - m["dec0"])


def handle(req):
    meth, rid, p = req.get("method", ""), req.get("id"), req.get("params") or []
    now = time.time()
    with lock:
        moving = now < m["slew_end"] or m["move"] != "none"
        if meth == "scope_get_location":
            return reply(meth, rid, [0.0, -0.0] if args.no_site else [args.lat, args.lon])
        if meth == "get_app_state":
            return reply(meth, rid, "Guiding" if args.guiding else "Idle")
        if meth == "scope_get_time":
            # As the AM3N on an ASIAIR Mini answered (6 Dec 2026): a list, the day and month not zero-padded.
            u = datetime.now(timezone.utc) + CLOCK_SHIFT
            return reply(meth, rid, [f"{u.year}-{u.month}-{u.day}T{u:%H:%M:%S}", "-0"])
        if meth == "scope_get_ra_dec":
            ra, dec = pointing(now)
            return reply(meth, rid, [ra, dec, 0.0])
        if meth == "scope_is_moving":
            return reply(meth, rid, "none")  # the AM3N said "none" even mid-move (6 Dec 2026)
        if meth == "scope_goto":
            if args.goto_fault:
                return reply(meth, rid, {"state": "fail"}, 300, "internal error")
            m["ra0"], m["dec0"] = pointing(now)
            m["ra"], m["dec"] = float(p[0]), float(p[1])
            m["slew_end"] = now + 3
            m["move"] = "none"
            return reply(meth, rid)
        if meth == "scope_move":
            d = str(p[0]) if p else "none"
            if d != "none" and now < m["slew_end"]:
                return reply(meth, rid, 0, 207, "slewing")
            if d != m["move"]:
                if m["move"] != "none":
                    print(f"    (moved {m['move']} for {now - m['move_since']:.2f} s)")
                m["move"], m["move_since"] = d, now
            return reply(meth, rid)
        if meth == "scope_abort_slew":
            m["ra"], m["dec"] = pointing(now)
            m["slew_end"], m["move"] = 0.0, "none"
            return reply(meth, rid)
        if meth == "scope_get_slew_rate":
            return reply(meth, rid, m["slew_idx"])
        if meth == "scope_set_slew_rate":
            m["slew_idx"] = int(p[0])
            return reply(meth, rid)
        if meth == "scope_set_track_mode":
            m["track_mode"] = str(p[0])
            return reply(meth, rid)
        if meth == "scope_set_track_state":
            m["tracking"] = bool(p[0])
            return reply(meth, rid)
        if meth == "scope_get_info":
            ra, dec = pointing(now)
            modes = ["Sidereal", "Solar", "Lunar"]
            return reply(meth, rid, {"RA": ra, "Dec": dec, "sidereal_time": lst_hours(now),
                                     "Lat": 0.0 if args.no_site else args.lat, "Lon": 0.0 if args.no_site else args.lon,
                                     "slew_rate_list": ["1x", "2x", "4x", "8x", "20x", "60x", "MAX/2", "MAX"],
                                     "slew_rate_index": m["slew_idx"], "is_enable_track": m["tracking"],
                                     "track_mode_list": modes, "track_mode_index": modes.index(m["track_mode"]) if m["track_mode"] in modes else 0,
                                     "pier_side": "west", "move_status": m["move"], "model": "Pretend mount"})
        if meth in ("test_connection", "get_connected_mount_info", "scope_get_cap", "scope_get_track_mode",
                    "scope_get_track_state", "scope_get_guide_rate"):
            return reply(meth, rid, {"test_connection": "server connected!", "get_connected_mount_info": {"model": "Pretend mount"},
                                     "scope_get_cap": ["goto", "sync", "park", "move"],
                                     "scope_get_track_mode": {"list": ["Sidereal", "Solar", "Lunar"], "index": 1 if m["track_mode"] == "Solar" else 0},
                                     "scope_get_track_state": m["tracking"], "scope_get_guide_rate": 0.5}[meth])
    return reply(meth, rid, 0, 103, "unknown method")


def client(conn, addr):
    print(f"{addr[0]} connected")
    conn.sendall(b'{"Event":"Version","PHDVersion":"pretend","Host":"ASI AIR guider","MsgVersion":1}\r\n')
    buf, n = b"", 0
    try:
        while True:
            data = conn.recv(4096)
            if not data:
                break
            buf += data
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if not line.strip():
                    continue
                try:
                    req = json.loads(line)
                except ValueError:
                    print(f"  bad line: {line[:80]!r}")
                    continue
                out = handle(req)
                print(f"  {req.get('method')} {json.dumps(req.get('params')) if 'params' in req else ''} -> {out.strip()[:120]}")
                n += 1
                if n % 5 == 0:  # the real port mixes PHD2 events in among the replies
                    out = '{"Event":"LoopingExposures","Timestamp":1,"Frame":%d}\r\n' % n + out
                conn.sendall(out.encode())
    except OSError:
        pass
    finally:
        with lock:
            if m["move"] != "none":
                print(f"  WARNING: the connection dropped with a move running ({m['move']}): a real mount would keep moving")
        conn.close()
        print(f"{addr[0]} disconnected")


srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("", args.port))
srv.listen()
print(f"Pretend ASIAIR on port {args.port}: site {args.lat}, {args.lon}" + (" (guiding)" if args.guiding else ""))
while True:
    c, a = srv.accept()
    threading.Thread(target=client, args=(c, a), daemon=True).start()
