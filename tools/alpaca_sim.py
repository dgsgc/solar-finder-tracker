#!/usr/bin/env python3
"""A pretend ASCOM Alpaca mount, for bench-testing the solar finder's PC mode without a mount or a PC.

Run it on the Mac while the Mac is on the same WiFi network as the finder (the finder's own network
works: join SolarFinder, then run this):
    python3 alpaca_sim.py [--lat 51.5] [--lon -0.1] [--port 11111] [--no-solar] [--no-pier] [--j2000]
Then on the finder's page choose PC mode and press Test connection, or Find the Sun.

It answers Alpaca discovery (UDP 32227) and the telescope requests the finder uses, and prints every
request. Slews take 3 s. Nothing moves, of course: the finder will search and then give up, unless a
lamp is in view. Use --flip-after N to change the side of pier N seconds after starting.
Standard library only.
"""
import argparse
import functools
import json
import socket
import threading
import time
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ap = argparse.ArgumentParser()
ap.add_argument("--lat", type=float, default=51.5)
ap.add_argument("--lon", type=float, default=-0.1)
ap.add_argument("--port", type=int, default=11111)
ap.add_argument("--no-solar", action="store_true", help="no solar tracking rate")
ap.add_argument("--no-pier", action="store_true", help="SideOfPier not implemented")
ap.add_argument("--j2000", action="store_true", help="EquatorialSystem = J2000")
ap.add_argument("--flip-after", type=float, default=0, help="change side of pier after this many seconds")
args = ap.parse_args()

print = functools.partial(print, flush=True)  # show each request straight away, even when piped
START = time.time()
lock = threading.Lock()
m = dict(connected=False, ra=0.0, dec=90.0, slew_end=0.0, tracking=False, rate=0, parked=True, pier=0,
         gr_ra=0.5 * 15.041 / 3600, gr_dec=0.5 * 15.041 / 3600, server_txn=0)


def slewing():
    return time.time() < m["slew_end"]


def side_of_pier():
    if args.flip_after and time.time() - START > args.flip_after:
        return 1 - m["pier"]
    return m["pier"]


GET = {
    "connected": lambda: m["connected"],
    "sitelatitude": lambda: args.lat,
    "sitelongitude": lambda: args.lon,
    "equatorialsystem": lambda: 2 if args.j2000 else 1,
    "canslewasync": lambda: True,
    "canpulseguide": lambda: True,
    "trackingrates": lambda: [0, 1, 3] if args.no_solar else [0, 1, 2, 3],
    "guideraterightascension": lambda: m["gr_ra"],
    "guideratedeclination": lambda: m["gr_dec"],
    "utcdate": lambda: datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%fZ"),
    "atpark": lambda: m["parked"],
    "slewing": slewing,
    "rightascension": lambda: m["ra"],
    "declination": lambda: m["dec"],
    "tracking": lambda: m["tracking"],
    "ispulseguiding": lambda: False,
}


def put(name, f):
    """Returns (value, error number, message)."""
    g = lambda k: f.get(k, [""])[0]
    if name == "connected":
        m["connected"] = g("Connected").lower() == "true"
    elif not m["connected"]:
        return None, 0x407, "Not connected"
    elif name == "unpark":
        m["parked"] = False
    elif name == "tracking":
        m["tracking"] = g("Tracking").lower() == "true"
    elif name == "trackingrate":
        r = int(g("TrackingRate"))
        if args.no_solar and r == 2:
            return None, 0x401, "Invalid value"
        m["rate"] = r
    elif name == "slewtocoordinatesasync":
        if m["parked"]:
            return None, 0x408, "Mount is parked"
        m["ra"], m["dec"] = float(g("RightAscension")), float(g("Declination"))
        m["slew_end"] = time.time() + 3
    elif name == "abortslew":
        m["slew_end"] = 0
    elif name == "pulseguide":
        pass
    else:
        return None, 0x400, f"{name} not implemented"
    return None, 0, ""


class H(BaseHTTPRequestHandler):
    def reply(self, value, err=0, msg="", txn=0, status=200):
        with lock:
            m["server_txn"] += 1
            body = {"ClientTransactionID": txn, "ServerTransactionID": m["server_txn"], "ErrorNumber": err, "ErrorMessage": msg}
        if value is not None:
            body["Value"] = value
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *a):
        pass

    def do_GET(self):
        u = urlparse(self.path)
        q = {k.lower(): v for k, v in parse_qs(u.query).items()}
        txn = int(q.get("clienttransactionid", ["0"])[0] or 0)
        if u.path == "/management/v1/configureddevices":
            print("GET configureddevices")
            return self.reply([{"DeviceName": "Pretend mount", "DeviceType": "Telescope", "DeviceNumber": 0, "UniqueID": "sim-1"}], txn=txn)
        parts = u.path.strip("/").split("/")
        if len(parts) != 5 or parts[:2] != ["api", "v1"] or parts[2] != "telescope" or parts[3] != "0":
            return self.reply(None, status=400)
        name = parts[4].lower()
        if name == "sideofpier":
            v = None if args.no_pier else side_of_pier()
            print(f"GET sideofpier -> {v}")
            return self.reply(v, *((0x400, "SideOfPier not implemented") if args.no_pier else (0, "")), txn=txn)
        if name not in GET:
            print(f"GET {name}: not implemented")
            return self.reply(None, 0x400, f"{name} not implemented", txn)
        with lock:
            v = GET[name]()
        if name not in ("slewing",):
            print(f"GET {name} -> {v}")
        self.reply(v, txn=txn)

    def do_PUT(self):
        u = urlparse(self.path)
        n = int(self.headers.get("Content-Length", 0))
        f = parse_qs(self.rfile.read(n).decode())
        txn = int(f.get("ClientTransactionID", ["0"])[0] or 0)
        name = u.path.strip("/").split("/")[-1].lower()
        shown = {k: v[0] for k, v in f.items() if not k.startswith("Client")}
        with lock:
            v, e, msg = put(name, f)
        print(f"PUT {name} {shown}" + (f" -> error {e}: {msg}" if e else ""))
        self.reply(v, e, msg, txn)


def discovery():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", 32227))
    while True:
        data, addr = s.recvfrom(256)
        if data.startswith(b"alpacadiscovery1"):
            print(f"discovery from {addr[0]}")
            s.sendto(json.dumps({"AlpacaPort": args.port}).encode(), addr)


threading.Thread(target=discovery, daemon=True).start()
print(f"Pretend Alpaca mount on port {args.port} (discovery on UDP 32227). Site {args.lat}, {args.lon}. Ctrl-C to stop.")
ThreadingHTTPServer(("", args.port), H).serve_forever()
