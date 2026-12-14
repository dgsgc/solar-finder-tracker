#!/usr/bin/env python3
"""Check the finder's PC mode against a real ASCOM Alpaca server, from the Mac.

It sends the same requests as the firmware (Mount.ino: the same paths, form fields and HTTP/1.0), saves
every reply, and runs the replies through the firmware's own parsers (alpaca_parse_check.cpp), so a
format the finder can't read shows up here rather than at the scope.

    python3 alpaca_check.py                    # discover the server; read only
    python3 alpaca_check.py --host 192.168.1.x --port 32323
    python3 alpaca_check.py --move             # also slew to the Sun, pulse guide, abort
    python3 alpaca_check.py --move --pretend-ha -1.5   # at any time: a pretend Sun 1.5 h east of the meridian

Moves are only sent to a device whose name says it is a simulator (ASCOM's Alpaca Simulators /
OmniSim, or the Telescope Simulator through ASCOM Remote). A real mount needs --real-mount as well,
a typed confirmation, the owner at the scope and the main scope's solar filter on or the scope capped.
"""
import argparse
import json
import math
import os
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
txn = 0


def discover(timeout=3.0):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.settimeout(0.5)
    s.sendto(b"alpacadiscovery1", ("255.255.255.255", 32227))
    end = time.time() + timeout
    while time.time() < end:
        try:
            d, a = s.recvfrom(1024)
            return a[0], int(json.loads(d)["AlpacaPort"])
        except (socket.timeout, ValueError, KeyError):
            continue
    raise SystemExit("No Alpaca server answered discovery. Is it running, and allowed through the firewall?")


class Alpaca:
    def __init__(self, host, port, dev=0):
        self.host, self.port, self.dev = host, port, dev
        self.log = []  # (what, body)

    def call(self, method, what, params=None, timeout=2.0):
        """The firmware's alpacaCall(): HTTP/1.0, form body for PUT, ClientID=7. Returns (status, body, seconds)."""
        global txn
        txn += 1
        path = what if what.startswith("/") else f"/api/v1/telescope/{self.dev}/{what}"
        t0 = time.time()
        c = socket.create_connection((self.host, self.port), timeout=timeout)
        c.settimeout(timeout)
        if method == "PUT":
            body = (params + "&" if params else "") + f"ClientID=7&ClientTransactionID={txn}"
            req = (f"PUT {path} HTTP/1.0\r\nHost: {self.host}\r\nContent-Type: application/x-www-form-urlencoded\r\n"
                   f"Content-Length: {len(body)}\r\n\r\n{body}")
        else:
            req = f"GET {path}{'&' if '?' in path else '?'}ClientID=7&ClientTransactionID={txn} HTTP/1.0\r\nHost: {self.host}\r\n\r\n"
        c.sendall(req.encode())
        data = b""
        try:
            while True:
                chunk = c.recv(65536)
                if not chunk:
                    break
                data += chunk
        except socket.timeout:
            pass
        c.close()
        dt = time.time() - t0
        head, _, body = data.partition(b"\r\n\r\n")
        status = int(head.split(b" ")[1]) if head.startswith(b"HTTP/") else 0
        body = body.decode(errors="replace").replace("\n", " ").replace("\r", " ")
        self.log.append((what if method == "GET" else "PUT " + what, body))
        return status, body, dt

    def value(self, method, what, params=None, timeout=2.0):
        st, body, dt = self.call(method, what, params, timeout)
        if st != 200:
            raise RuntimeError(f"{method} {what}: HTTP {st} {body[:80]}")
        j = json.loads(body)
        if j.get("ErrorNumber", 0):
            raise RuntimeError(f"{what}: {j.get('ErrorMessage')} ({j['ErrorNumber']})")
        return j.get("Value")


def parse_check(log):
    """Runs the firmware's parsers over the saved replies. Returns (output, sun (ra, dec, alt) or None)."""
    exe = os.path.join(tempfile.gettempdir(), "sft_alpaca_parse_check")
    src = os.path.join(HERE, "alpaca_parse_check.cpp")
    subprocess.run(["c++", "-std=c++17", "-O1", "-w", "-I", os.path.join(HERE, "..", "SolarFinder"), src, "-o", exe], check=True)
    tsv = "".join(f"{w}\t{b}\n" for w, b in log)
    r = subprocess.run([exe], input=tsv, capture_output=True, text=True)
    sun = None
    lines = []
    for ln in r.stdout.splitlines():
        if ln.startswith("SUN "):
            sun = tuple(float(x) for x in ln.split()[1:])
        else:
            lines.append(ln)
    return "\n".join(lines), sun, r.returncode


def sep_arcmin(ra1, d1, ra2, d2):
    r1, r2, a, b = math.radians(ra1 * 15), math.radians(ra2 * 15), math.radians(d1), math.radians(d2)
    c = math.sin(a) * math.sin(b) + math.cos(a) * math.cos(b) * math.cos(r1 - r2)
    return math.degrees(math.acos(max(-1.0, min(1.0, c)))) * 60


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host")
    ap.add_argument("--port", type=int, default=11111)
    ap.add_argument("--move", action="store_true", help="slew, pulse guide and abort (simulators only)")
    ap.add_argument("--real-mount", action="store_true", help="allow moves on a device that isn't a simulator")
    ap.add_argument("--pretend-ha", type=float, help="slew to a pretend Sun this many hours from the meridian "
                    "(the real Sun's Dec; - = east), so the moves work at night. A bare mount only: no scope on it")
    ap.add_argument("--save", help="write the raw replies here (tab-separated)")
    a = ap.parse_args()

    host, port = (a.host, a.port) if a.host else discover()
    print(f"Alpaca server {host}:{port}")
    al = Alpaca(host, port)
    st, body, _ = al.call("GET", "/management/v1/configureddevices")
    devs = [d for d in json.loads(body)["Value"] if d["DeviceType"].lower() == "telescope"]
    if not devs:
        raise SystemExit("No telescope device on this server.")
    al.dev = devs[0]["DeviceNumber"]
    name = devs[0]["DeviceName"]
    print(f"Telescope device {al.dev}: {name}")

    if not al.value("GET", "connected"):
        al.value("PUT", "connected", "Connected=True", timeout=15)
    for w in ("connected", "sitelatitude", "sitelongitude", "equatorialsystem", "canslewasync", "canpulseguide",
              "trackingrates", "sideofpier", "guideraterightascension", "guideratedeclination", "utcdate", "atpark",
              "tracking", "rightascension", "declination"):
        al.call("GET", w)

    out, sun, rc = parse_check(al.log)
    print("\nThe firmware's parsers on the replies:")
    print(out)
    if rc:
        print("PROBLEM: the firmware couldn't read some replies (above).")
    if sun is None:
        raise SystemExit("No Sun position: the site or time couldn't be read.")
    ra, dec, alt = sun
    print(f"\nSun from the driver's site and clock (the firmware's formula): RA {ra:.4f} h, Dec {dec:+.3f}, alt {alt:.1f}")

    if a.move:
        sim = "simulator" in name.lower()
        if not sim and not a.real_mount:
            raise SystemExit(f"'{name}' doesn't call itself a simulator: no moves sent (add --real-mount, at the scope).")
        if not sim and input("REAL MOUNT. Solar filter on or scope capped, and you're at the scope? Type MOVE: ").strip() != "MOVE":
            raise SystemExit("Not confirmed.")
        if a.pretend_ha is not None:
            lst = al.value("GET", "siderealtime")
            lat = al.value("GET", "sitelatitude")
            ra = (lst - a.pretend_ha) % 24
            alt = math.degrees(math.asin(math.sin(math.radians(lat)) * math.sin(math.radians(dec)) + math.cos(math.radians(lat))
                                         * math.cos(math.radians(dec)) * math.cos(math.radians(a.pretend_ha * 15))))
            print(f"Pretend Sun: RA {ra:.4f} h, Dec {dec:+.3f} ({a.pretend_ha:+.1f} h from the meridian, altitude {alt:.0f} deg)")
            if alt < 10:
                raise SystemExit("The pretend Sun would be below 10 degrees: pick a --pretend-ha nearer 0.")
            if not sim and input("A full slew follows. Mount clear, no scope on it, hand near the power? Type MOVE: ").strip() != "MOVE":
                raise SystemExit("Not confirmed.")
        elif alt < 5:
            raise SystemExit("The Sun is below 5 degrees: the finder would refuse, so no slew.")
        moves(al, ra, dec)
        out2, _, rc2 = parse_check(al.log)
        bad = [l for l in out2.splitlines() if "NOT" in l]
        print("\nParsers over every reply, moves included: " + ("all readable" if not bad else "PROBLEMS:\n" + "\n".join(bad)))
    if a.save:
        with open(a.save, "w") as f:
            f.writelines(f"{w}\t{b}\n" for w, b in al.log)
        print(f"Replies saved to {a.save}")


def moves(al, ra, dec):
    print("\nMoves (the firmware's order):")
    if al.value("GET", "atpark"):
        al.value("PUT", "unpark", timeout=30)
        print("  unparked")
    al.value("PUT", "tracking", "Tracking=True")
    try:
        al.value("PUT", "trackingrate", "TrackingRate=2")
        print(f"  tracking on, rate now {al.value('GET', 'trackingrate')} (2 = solar)")
    except RuntimeError as e:
        print(f"  solar rate refused: {e}")

    def slew(r, d, label):
        t0 = time.time()
        st, body, dt = al.call("PUT", "slewtocoordinatesasync", f"RightAscension={r % 24:.6f}&Declination={d:.5f}", timeout=5)
        j = json.loads(body) if st == 200 else {}
        if st != 200 or j.get("ErrorNumber"):
            print(f"  {label}: REFUSED: HTTP {st} {body[:120]}")
            return False
        print(f"  {label}: accepted in {dt * 1000:.0f} ms", end="", flush=True)
        while al.value("GET", "slewing"):
            time.sleep(0.4)
            if time.time() - t0 > 180:
                al.call("PUT", "abortslew")
                print(" ... still slewing after 3 min: aborted")
                return False
        r1, d1 = al.value("GET", "rightascension"), al.value("GET", "declination")
        print(f"; done after {time.time() - t0:.1f} s; now RA {r1:.4f} h Dec {d1:+.3f} "
              f"({sep_arcmin(r, d, r1, d1):.2f}' from the target); side of pier {al.value('GET', 'sideofpier')}")
        return True

    if not slew(ra, dec, "slew to the Sun"):
        return
    slew(ra, dec + 0.5, "calibration slew 0.5 deg north")
    slew(ra - 0.5 / 15 / math.cos(math.radians(dec)), dec + 0.5, "calibration slew 0.5 deg east")
    slew(ra, dec, "back to the Sun")
    time.sleep(1.0)

    gr = al.value("GET", "guideraterightascension") * 3600  # arcsec/s
    gd = al.value("GET", "guideratedeclination") * 3600
    print(f"  guide rates: RA {gr:.2f}\"/s, Dec {gd:.2f}\"/s; pulses of 2000 ms:")
    names = ["north", "south", "east", "west"]
    for dirn in (0, 1, 2, 3):
        r0, d0 = al.value("GET", "rightascension"), al.value("GET", "declination")
        t0 = time.time()
        st, body, dt = al.call("PUT", "pulseguide", f"Direction={dirn}&Duration=2000", timeout=5.0)
        j = json.loads(body) if st == 200 else {}
        if st != 200 or j.get("ErrorNumber"):
            print(f"    {names[dirn]}: REFUSED: HTTP {st} {body[:100]}")
            continue
        while al.value("GET", "ispulseguiding"):
            time.sleep(0.1)
        busy = time.time() - t0
        r1, d1 = al.value("GET", "rightascension"), al.value("GET", "declination")
        dra = ((r1 - r0 + 12) % 24 - 12) * 15 * 3600 * math.cos(math.radians(d1))
        ddec = (d1 - d0) * 3600
        print(f"    {names[dirn]:5}: reply after {dt * 1000:4.0f} ms, guiding for {busy:.2f} s; "
              f"moved RA {dra:+6.1f}\" Dec {ddec:+6.1f}\" (expected about {2 * (gd if dirn < 2 else gr * math.cos(math.radians(d1))):.1f}\")")

    st, body, dt = al.call("PUT", "slewtocoordinatesasync", f"RightAscension={ra % 24:.6f}&Declination={dec + 40:.5f}", timeout=5)  # long enough not to finish in 1 s
    time.sleep(1.0)
    al.call("PUT", "abortslew")
    time.sleep(0.5)
    print(f"  abort: slew started, abortslew sent after 1 s; slewing now {al.value('GET', 'slewing')}")
    slew(ra, dec, "back to the Sun")


if __name__ == "__main__":
    main()
