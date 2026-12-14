#!/usr/bin/env python3
"""Solar Finder: INDI check (read only).

Connects to an INDI server (StellaVita, StellarMate, Astroberry, KStars/Ekos...) on port 7624, lists what
its mount offers, and writes indi-report.txt next to this script. It only reads: it never sends a command,
so the mount does not move.

    python3 indi_probe.py 192.168.1.50        (or host:port)
    python3 indi_probe.py                     (asks for the address)
    python3 indi_probe.py indi-raw.txt        (reports on a capture from stellavita-check.bat or nc)

Python 3.7 or later, nothing to install.
"""
import os
import re
import socket
import sys
import time
import xml.etree.ElementTree as ET
from datetime import datetime, timezone

PORT = 7624
LISTEN_S = 6  # how long to collect what the server sends


def parse_ts(s):
    try:
        return datetime.strptime(s[:19], "%Y-%m-%dT%H:%M:%S").replace(tzinfo=timezone.utc).timestamp()
    except (ValueError, TypeError):
        return None


def fetch(host, port):
    """What the server sends in LISTEN_S seconds after getProperties: (bytes, error)."""
    try:
        sock = socket.create_connection((host, port), timeout=5)
    except OSError as e:
        return None, str(e)
    sock.settimeout(0.5)
    sock.sendall(b'<getProperties version="1.7"/>\n')
    chunks = []
    end = time.time() + LISTEN_S
    while time.time() < end:
        try:
            data = sock.recv(65536)
        except socket.timeout:
            continue
        except OSError:
            break
        if not data:
            break
        chunks.append(data)
    sock.close()
    return b"".join(chunks), None


def parse(data):
    """Returns (props, devices_in_order, newest_rig_timestamp, error)."""
    parser = ET.XMLPullParser(events=("end",))
    parser.feed("<stream>")
    props, devices, newest = {}, [], None
    try:
        parser.feed(data.decode("utf-8", "replace"))
    except ET.ParseError as e:
        err = "the server sent something that isn't INDI XML (%s)" % e
    else:
        err = None
    for _, el in parser.read_events():
        tag = el.tag
        if not (tag.endswith("Vector") and (tag.startswith("def") or tag.startswith("set"))):
            continue
        dev, name = el.get("device", "?"), el.get("name", "?")
        if dev not in devices:
            devices.append(dev)
        ts = parse_ts(el.get("timestamp"))
        if ts and (newest is None or ts > newest):
            newest = ts
        p = props.setdefault((dev, name), {"kind": tag[3:-6], "elems": {}, "labels": {}})
        p["state"] = el.get("state", p.get("state", "?"))
        if el.get("perm"):
            p["perm"] = el.get("perm")
        for child in el:
            if child.get("name"):
                p["elems"][child.get("name")] = (child.text or "").strip()
                if child.get("label"):
                    p["labels"][child.get("name")] = child.get("label")
        el.clear()
    return props, devices, newest, err


def num(s):
    s = (s or "").strip()
    try:
        return float(s)
    except ValueError:
        parts = s.replace(":", " ").split()
        try:
            v = sum(abs(float(x)) / 60 ** i for i, x in enumerate(parts))
            return -v if s.startswith("-") else v
        except ValueError:
            return None


def main():
    arg = sys.argv[1] if len(sys.argv) > 1 else input("StellaVita (INDI) address, e.g. 192.168.1.50: ").strip()
    arg = arg.strip("'\" ")
    pause = len(sys.argv) <= 1  # started by double-click: keep the window open at the end
    out = []
    say = out.append

    if os.path.isfile(arg):
        # A capture saved by stellavita-check.bat or the Mac Terminal line: report on it here.
        with open(arg, "rb") as f:
            data = f.read()
        m = re.search(rb"indi-raw host=(\S*) port=(\d*) laptop-utc=(\S+)", data[:300])
        host, port = (m.group(1).decode(), int(m.group(2) or PORT)) if m else ("?", PORT)
        now = parse_ts(m.group(3).decode()) + LISTEN_S if m else None  # the capture ends about LISTEN_S after its start
        report_path = os.path.splitext(os.path.abspath(arg))[0] + "-report.txt"
        say("Solar Finder INDI check, from the capture %s" % os.path.basename(arg))
        err = None
    else:
        host, port = arg, PORT
        if arg.count(":") == 1:
            host, p = arg.split(":")
            port = int(p)
        say("Solar Finder INDI check, %s UTC" % datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M:%S"))
        data, err = fetch(host, port)
        now = time.time()
        report_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "indi-report.txt")
    say("Server: %s port %d" % (host, port))
    say("")

    props, devices, newest, perr = parse(data) if data is not None else (None, None, None, err)
    err = err or perr
    if props is None:
        say("COULD NOT CONNECT: %s" % err)
        say("Check: the address is right, this computer is on the same WiFi, and the rig's INDI server is on")
        say("(on StellaVita, the mount must be set up and connected in its app).")
    elif not props:
        say("Connected, but the server sent nothing in %d s. %s" % (LISTEN_S, err or ""))
    else:
        report(props, devices, newest, now, say)
        if err:
            say("")
            say("Note: " + err)

    text = "\n".join(out) + "\n"
    print()
    print(text)
    path = report_path
    try:
        with open(path, "w") as f:
            f.write(text)
        print("Saved to %s - please send this file back." % path)
    except OSError as e:
        print("Couldn't save the report (%s); copy the text above instead." % e)
    if pause:
        input("Press Enter to close.")


def report(props, devices, newest, now, say):
    def has(dev, name):
        return (dev, name) in props

    say("Devices:")
    mount = None
    for d in devices:
        info = props.get((d, "DRIVER_INFO"), {}).get("elems", {})
        iface = info.get("DRIVER_INTERFACE", "")
        is_mount = iface.isdigit() and int(iface) & 1
        say("  %-30s driver %s %s, interface %s%s" % (d, info.get("DRIVER_NAME", "?"), info.get("DRIVER_VERSION", ""),
                                                   iface or "?", "  <- mount" if is_mount else ""))
        if is_mount and mount is None:
            mount = d
    if mount is None:
        for d in devices:
            if has(d, "EQUATORIAL_EOD_COORD") or has(d, "EQUATORIAL_COORD"):
                mount = d
                break
    say("")
    if mount is None:
        say("NO MOUNT FOUND. Set up and connect the mount in the StellaVita app, then run this again.")
        return

    def el(name):
        return props.get((mount, name), {}).get("elems", {})

    def st(name):
        return props.get((mount, name), {}).get("state", "-")

    problems, notes = [], []
    say("Mount: %s" % mount)
    conn = el("CONNECTION")
    connected = conn.get("CONNECT") == "On"
    say("  Connected:        %s" % ("yes" if connected else "NO"))
    if not connected:
        say("")
        say("RESULT: the mount isn't connected. Connect it in the StellaVita app and run this again.")
        return

    coord = "EQUATORIAL_EOD_COORD" if has(mount, "EQUATORIAL_EOD_COORD") else "EQUATORIAL_COORD"
    ra, dec = num(el(coord).get("RA")), num(el(coord).get("DEC"))
    if ra is not None and dec is not None:
        say("  Pointing:         RA %.4f h, Dec %.3f deg (%s, %s)" % (ra, dec, coord, st(coord)))
    else:
        say("  Pointing:         NOT REPORTED")
        problems.append("no RA/Dec from the mount")

    geo = el("GEOGRAPHIC_COORD")
    lat, lon = num(geo.get("LAT")), num(geo.get("LONG"))
    if lat is None or lon is None:
        say("  Site:             NOT REPORTED")
        problems.append("no site (latitude/longitude)")
    elif abs(lat) < 0.01 and abs(lon) < 0.01:
        say("  Site:             0, 0 (not set)")
        problems.append("the site is 0,0: set the location in the StellaVita app")
    else:
        lon = lon - 360 if lon > 180 else lon
        say("  Site:             set (lat %d, lon %d, rounded)" % (round(lat), round(lon)))

    modes = el("TELESCOPE_TRACK_MODE")
    if modes:
        on = [k for k, v in modes.items() if v == "On"]
        say("  Tracking rates:   %s (now: %s)" % (", ".join(modes), ", ".join(on) or "none"))
        if "TRACK_SOLAR" not in modes:
            notes.append("no solar tracking rate: the finder will track at sidereal and correct more often")
    else:
        say("  Tracking rates:   NOT REPORTED")
        notes.append("no tracking-rate list: the finder can't set solar rate")
    ts = el("TELESCOPE_TRACK_STATE")
    if ts:
        say("  Tracking:         %s" % ("on" if ts.get("TRACK_ON") == "On" else "off"))

    pulses = has(mount, "TELESCOPE_TIMED_GUIDE_NS") and has(mount, "TELESCOPE_TIMED_GUIDE_WE")
    say("  Guide pulses:     %s" % ("yes" if pulses else "NO"))
    gr = el("GUIDE_RATE")
    if gr:
        say("  Guide rate:       %s" % ", ".join("%s %s" % (k, v) for k, v in gr.items()))
    motion = has(mount, "TELESCOPE_MOTION_NS") and has(mount, "TELESCOPE_MOTION_WE")
    say("  Manual motion:    %s" % ("yes" if motion else "NO"))
    if not pulses and not motion:
        problems.append("neither guide pulses nor manual motion: the finder can't make small corrections")
    elif not pulses:
        notes.append("no guide pulses: the finder will use manual motion instead")
    rates = props.get((mount, "TELESCOPE_SLEW_RATE"), {})
    if rates.get("elems"):
        names = [rates["labels"].get(k, k) for k in rates["elems"]]
        say("  Slew rates:       %s" % ", ".join(names))
    say("  Goto:             %s" % ("yes" if has(mount, "ON_COORD_SET") else "NOT REPORTED"))
    say("  Abort:            %s" % ("yes" if has(mount, "TELESCOPE_ABORT_MOTION") else "NOT REPORTED"))
    if not has(mount, "ON_COORD_SET"):
        problems.append("no goto (ON_COORD_SET)")
    pier = el("TELESCOPE_PIER_SIDE")
    if pier:
        say("  Pier side:        %s" % ", ".join(k for k, v in pier.items() if v == "On"))
    park = el("TELESCOPE_PARK")
    if park:
        say("  Parked:           %s" % ("yes" if park.get("PARK") == "On" else "no"))
        if park.get("PARK") == "On":
            notes.append("the mount is parked: unpark it before using the finder")

    say("")
    if newest and now:
        say("Rig clock: %+d s from the laptop's clock (only a rough check)" % int(round(newest - now)))
    elif newest:
        say("Rig clock: newest message %s UTC (laptop time not recorded)" % datetime.fromtimestamp(newest, timezone.utc).strftime("%Y-%m-%d %H:%M:%S"))
    else:
        say("Rig clock: no timestamps seen")
        notes.append("no timestamps: the finder uses its own clock instead")

    say("")
    say("All properties of the mount:")
    names = sorted(n for (d, n) in props if d == mount)
    for i in range(0, len(names), 3):
        say("  " + "  ".join("%-28s" % n for n in names[i:i + 3]))

    say("")
    if problems:
        say("RESULT: needs attention")
        for p in problems:
            say("  - " + p)
    else:
        say("RESULT: looks good for the Solar Finder")
    for n in notes:
        say("  note: " + n)


if __name__ == "__main__":
    main()
