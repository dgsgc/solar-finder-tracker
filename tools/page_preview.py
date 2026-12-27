#!/usr/bin/env python3
"""Serves the finder's web page on the Mac with pretend data, to work on the page without the board.

    python3 page_preview.py [--port 8765]
then open http://localhost:8765/ (the phone page). Pick a scene with http://localhost:8765/mock?scene=NAME
(branch, branchpart, connecting, wifirefused, moon, moonhold, jupiterdone, moonrefused, filtersoff, setup, idle, waiting, found, calibrating, centring, holding, finding, nofilter, error, mountbad, relocating, stopped,
pc, asiair, indi; first-time setup: joined, linked, setupfind, setupcal; the main camera check: mcair, mcsub, mcoffer, mcsearch, mccentre, mcask, mcfail, framing).
The pretend finder is the phone-only S3 build on an ASIAIR; waiting and found: after something else moved the mount.
The page's own buttons also move between scenes roughly as the finder would.
Needs Pillow for the pretend live view (pip install pillow); without it the picture stays black.
"""
import argparse, copy, io, json, math, os, re, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
PAGE_H = os.path.join(HERE, "..", "SolarFinder", "Page.h")

def page():
    src = open(PAGE_H, encoding="utf-8").read()
    return re.search(r'R"HTML\((.*)\)HTML"', src, re.S).group(1).encode()

BASE = {
    "mode": "idle", "camOk": True, "w": 320, "h": 240, "frame": 0,
    "sun": {"found": True, "partial": False, "x": 171.4, "y": 112.8, "d": 13.2, "peak": 231, "bg": 12},
    "target": {"x": 160.0, "y": 120.0}, "errPx": 0, "errArcmin": 0, "arcsecPerPx": 146.2, "expDiam": 13.1,
    "sharp": 412, "deadzone": 1.5, "cal": {"valid": True, "raSid": 0.48, "decSid": 0.51},
    "cfg": {"aec": 40, "gain": 0, "autoexp": 1, "hold": 1, "deadzone": 1.5, "aggr": 0.6, "settle": 800,
            "focal": 16.0},
    "fw": "Dec  2 2026 10:00:00", "targetSet": True, "exp": "ok", "capturing": False,
    "pc": {"drive": 2, "ssid": "ASIAIR_1234", "passSet": True, "host": "", "port": 4400, "dev": -1, "mountType": 0, "altaz": False,
           "sta": "joined, 10.0.0.23", "link": "connected to 10.0.0.1:4400 (device 0)", "err": "", "search": -1,
           "relocating": False, "relocPct": -1},
    "wait": {"seen": False, "stillS": 0}, "heap": 74210, "sensor": "OV2640", "largest": 34804,
    "board": "ESP32-S3", "psram": True, "camCore": True, "visual": False, "useSet": False, "temp": {"c": 52.3, "max": 58.1, "hot": 75}, "body": "Sun", "nightTest": True, "nightMoves": False, "filtersOk": False, "filtersOff": False, "safety": False, "decBl": 2500, "frameSize": 1,
    "frameSizes": ["320x240", "640x480", "800x600", "1024x768", "1280x1024"],
    "stateText": "IDLE", "hint": "", "log": [], "holdS": -1, "holdMax": 0.0, "tcPct": -1, "stopWhy": "",
    "mc": {"st": "off", "msg": "", "auto": True, "cont": False, "ask": False, "pic": False, "subs": 0, "crop": False, "hand": False, "kind": "none",
           "w": 0, "h": 0, "cx": 0, "cy": 0, "r": 0, "off": 0, "err": ""},
}

# First-time setup, the finder holding the Sun in the middle of its picture, and the main camera check under way.
def check(s, **mc):
    s.update(targetSet=False, mode="centring", stateText="HOLDING (centred)", holdS=40, holdMax=0.6)
    s["sun"].update(x=160.3, y=119.8)
    s["mc"].update(mc)

def scene(name):
    s = copy.deepcopy(BASE)
    t = time.time()
    if name.startswith("night:") or name in ("moon", "moonhold"):  # finding or holding the Moon, finding a planet
        body = {"moon": "Moon", "moonhold": "Moon"}.get(name) or name[6:].capitalize(); hold = name == "moonhold"
        s.update(mode="centring" if hold else "finding", body=body, filtersOff=True, stateText="HOLDING (centred)" if hold else "SLEWING", holdS=20 if hold else -1)
        s["sun"].update(found=hold, x=160.2, y=119.9)
    elif name in ("known", "knownoff"):  # joined, with a mount known from before: it answers after 2 s (known), or never does
        s["pc"].update(ssid="HomeWiFi", sta="joined, 192.168.1.77", host="192.168.1.60", link="not connected")
        dt = t - state.get("tested", 1e12)
        if 0 <= dt < 2: s["busy"] = "pctest"
        elif dt >= 2 and name == "known": s["pc"]["link"] = "connected to 192.168.1.60:4400 (device 0)"
        elif dt >= 2: s["pc"]["err"] = "No answer from the ASIAIR at 192.168.1.60:4400"
        s.update(targetSet=False); s["cal"]["valid"] = False
    elif name == "away":  # the ASIAIR stopped answering for a moment
        s.update(mode="centring", body="Jupiter", filtersOff=True, holdS=400, stateText="HOLDING (centred)")
        s["watch"] = {"on": True, "set": 1, "r": 10.0, "lost": 0}; s["pc"].update(away=20)
    elif name.startswith("watch"):  # a planet centred and watched: watchjupiter, watchhidden, watchback
        s.update(mode="centring", body="Jupiter", filtersOff=True, holdS=400, stateText="CENTRING" if name == "watchback" else "HOLDING (centred)", errArcmin=9 if name == "watchback" else 1)
        s["watch"] = {"on": True, "set": 1, "r": 10.0, "lost": 40 if name == "watchhidden" else 0}
        s["sun"].update(found=name != "watchhidden", x=163.9 if name == "watchback" else 160.2, y=119.9, d=2); s["mc"].update(st="done", quiet=True)
    elif name in ("jupiterdone", "moonrefused", "filtersoff"):
        s.update(filtersOff=True, stopWhy={"jupiterdone": "Jupiter centred: start capturing. Tracking left at Sidereal.", "filtersoff": "",
                                           "moonrefused": "The Moon is too low (4°; 10° or more needed)."}[name])
    elif name in ("branch", "branchpart"):  # holding, something in front of the Sun: waiting, or steering by its edge
        full = name == "branch"
        s.update(mode="centring", stateText="WAITING (something is in front of the Sun)" if full else "HOLDING (centred)", holdS=-1 if full else 700)
        s["sun"].update(x=160.2, y=119.9, covered=2 if full else 1)
    elif name == "connecting":  # Find pressed, the finder still talking to the ASIAIR
        s.update(busy="start"); s["pc"]["link"] = "not connected"
    elif name == "wifirefused":
        s["pc"].update(sta="refused: check the password", link="not connected", ip="")
    elif name == "setup":
        s.update(targetSet=False, stateText="IDLE"); s["cal"]["valid"] = False
        s["pc"].update(ssid="", sta="not set", link="not connected")
    elif name == "joined":    # first-time setup: on the WiFi, the mount not found yet
        s.update(targetSet=False); s["cal"]["valid"] = False; s["pc"].update(ssid="HomeWiFi", sta="joined, 192.168.1.77", link="not connected")
    elif name == "linked":    # first-time setup: the mount found
        s.update(targetSet=False); s["cal"]["valid"] = False
    elif name in ("setupfind", "setupcal"):  # first-time setup: Find under way, then learning the mount
        s.update(targetSet=False, mode="finding" if name == "setupfind" else "calibrating", stateText="CALIBRATING"); s["cal"]["valid"] = False
    elif name == "relocating":
        s["pc"].update(link="not connected", host="192.168.1.60", ssid="HomeWiFi", err="No answer from the ASIAIR at 192.168.1.60:4400",
                       relocating=True, relocPct=int(t * 10) % 100)
    elif name == "stopped":
        s.update(stopWhy="Sun lost for too long. Stopped.")
    elif name == "mountbad":
        s["pc"].update(link="not connected", err="No answer from the ASIAIR at 10.0.0.1:4400")
    elif name == "waiting":
        s.update(mode="waiting", stateText="WAITING (get the sun into view)", hint="No bright spot")
        s["sun"]["found"] = False
    elif name == "found":
        s.update(mode="waiting", stateText="SUN FOUND (stop the GoTo; taking over when still)")
        s["wait"] = {"seen": True, "stillS": round((t % 4), 1)}
    elif name == "calibrating":
        s.update(mode="calibrating", stateText="CALIBRATING"); s["cal"]["valid"] = False
    elif name == "centring":
        s.update(mode="centring", stateText="CENTRING")
    elif name == "holding":
        s.update(mode="centring", stateText="HOLDING (centred)")
        s["sun"].update(x=160.6, y=119.7); s.update(holdS=int(t) % 3000 + 754, holdMax=2.3)
    elif name == "finding":
        s.update(mode="finding", stateText="SEARCHING FOR THE SUN"); s["sun"]["found"] = False
        s["pc"].update(drive=1, search=int(t / 3) % 24, link="connected to 192.168.1.50:11111 (device 0)",
                       sta="joined, 192.168.1.77")
    elif name == "pc":
        s["pc"].update(drive=1, ssid="RigNet", passSet=True, link="connected to 192.168.1.50:11111 (device 0)",
                       sta="joined, 192.168.1.77")
    elif name == "asiair":
        s["pc"].update(drive=2, ssid="ASIAIR_1234", passSet=True, port=4400, link="connected to 10.0.0.1:4400 (device 0)",
                       sta="joined, 10.0.0.23")
    elif name == "indi":
        s["pc"].update(drive=3, ssid="StellarMate", passSet=True, host="stellarmate.local",
                       link="connected to EQMod Mount on 10.250.250.1", sta="joined, 10.250.250.34")
    elif name == "nofilter":
        s.update(exp="nofilter", hint="Still overexposed at the shortest exposure. CHECK THE SOLAR FILTER: it may be missing or damaged.")
        s["sun"].update(found=False, peak=255, bg=250); s["cfg"]["aec"] = 1
    elif name == "mcsub":     # ASIAIR: waiting for the user's sub
        check(s, st="sub", ask=True, msg="Take a sub in the ASIAIR app. Is the Sun in it? The finder reads the sub too, which takes a minute or two.")
    elif name == "mcoffer":   # ASIAIR: a sub showed the Sun off the middle: offer to centre it
        check(s, st="done", offer=True, subs=1, kind="partial", w=1280, h=960, cx=1080, cy=250, r=341,
              msg="Your sub shows the Sun 81% of the way from the middle to the edge. Centre it? The finder makes a small test "
                  "move and reads one or two more subs (a minute or two each).")
        s["targetSet"] = True
    elif name == "mcsearch":  # no Sun in the sub: searching round
        check(s, st="hold", msg="No Sun in the main camera yet: searching round (step 3).", subs=3, kind="dark", w=1280, h=960)
        s["sun"].update(x=166.0, y=113.5)
    elif name == "mccentre":  # subs coming on their own: centring
        check(s, st="sub", msg="Take another sub. The finder moved the scope a little to learn how your camera is turned.",
              subs=6, kind="partial", w=1280, h=960, cx=1080, cy=250, r=341)
    elif name == "mcair":     # ASIAIR (full auto): asks, and reads saved Previews
        check(s, st="sub", ask=True, msg="The finder checks it: if the Sun isn't in it, it searches round, and if it's off the middle, it centres it.")
    elif name == "mcask":     # PC mode: the page asks
        check(s, st="sub", auto=False, ask=True, msg="")
        s["pc"].update(drive=1, ssid="RigNet", link="connected to 192.168.1.50:11111 (device 0)", sta="joined, 192.168.1.77")
    elif name == "mcfail":    # searched 1 deg, nothing
        check(s, st="fail", subs=48, kind="dark", w=1280, h=960, msg="No Sun in the main camera within 1 deg of where the finder points. "
              "Check that the finder's bracket points the same way as the scope, then Check again.")
    elif name == "mchand":    # visual: Sun in the eyepiece, centring it by eye
        s.update(mode="centring", stateText="HOLDING (centred)", holdS=40, holdMax=0.8, targetSet=True, visual=True)
        s["sun"].update(x=160.3, y=119.8)
        s["mc"].update(st="frame", hand=True, msg="Moved 3.0'. Centred in the eyepiece? Press Done.")
    elif name == "framing":   # target set, holding; framing moved 3'
        s.update(mode="centring", stateText="HOLDING (centred)", holdS=300, holdMax=0.8)
        s["sun"].update(x=160.3, y=119.8)
        s["mc"].update(st="frame", pic=True, msg="Framing moved 3.0' from the saved target. Take a Preview to check, then press Keep it here.")
    elif name == "error":
        s.update(mode="error", camOk=False, stateText="ERROR", hint="Camera init failed (0x106). Check the ribbon cable.")
        s["sun"]["found"] = False
    if s["sun"]["found"]:
        ex, ey = s["target"]["x"] - s["sun"]["x"], s["target"]["y"] - s["sun"]["y"]
        s["errPx"] = round(math.hypot(ex, ey), 2)
        s["errArcmin"] = round(s["errPx"] * s["arcsecPerPx"] / 60, 2)
    s["frame"] = int(t * 8)
    s["log"] = LOG[-20:]
    return s

SCANS = {}
LOG = ["10:00:01 Finder ready. Saved calibration loaded."]
state = {"scene": "idle"}

def log(msg):
    LOG.append(time.strftime("%H:%M:%S ") + msg)

def mainsub(s):
    """The main camera's last sub as the finder serves it (/mainsub): width, height (2 bytes each), 8-bit cells."""
    mc = s["mc"]; w, h = 160, 120
    out = bytearray([w & 255, w >> 8, h & 255, h >> 8])
    k = w / max(1, mc["w"] or 1280)
    for j in range(h):
        for i in range(w):
            d = math.hypot(i + 0.5 - mc["cx"] * k, j + 0.5 - mc["cy"] * k) if mc["r"] else 1e9
            out.append(max(0, min(255, int(235 - 60 * (d / (mc["r"] * k)) ** 2))) if d < mc["r"] * k else 6 + (i * 7 + j * 13) % 5)
    return bytes(out)

def snap(s):
    try:
        from PIL import Image, ImageDraw, ImageFilter
    except ImportError:
        return b""
    im = Image.new("L", (320, 240), 255 if s["exp"] == "nofilter" else 8)
    if s["sun"]["found"]:
        d = ImageDraw.Draw(im); x, y, r = s["sun"]["x"], s["sun"]["y"], s["sun"]["d"] / 2
        d.ellipse([x - r, y - r, x + r, y + r], fill=235)
        if s["body"] == "Moon": d.ellipse([x - r * 1.75, y - r * 1.05, x + r * .15, y + r * 1.05], fill=8)  # partly lit
        im = im.filter(ImageFilter.GaussianBlur(0.8))
    b = io.BytesIO(); im.save(b, "JPEG", quality=70); return b.getvalue()

NEXT = {"start": {"idle": "waiting", "pc": "finding"}, "stop": None}

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, body, ctype, code=200):
        self.send_response(code); self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body))); self.send_header("Cache-Control", "no-store")
        self.end_headers(); self.wfile.write(body)
    def do_POST(self): self.do_GET()
    def do_GET(self):
        u = urlparse(self.path); q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if u.path == "/":
            b = page().replace(b"var T0='dark';", b"var T0='dark';localStorage.setItem('sfTheme','night');") if "night" in u.query else page()  # /?night: the red view
            if q.get("body"): b = b.replace(b"let bodySel='Sun'", b"let bodySel='" + q["body"].encode() + b"'")  # /?body=Moon or Planets: opens on that
            return self.send(b, "text/html; charset=utf-8")
        if u.path == "/apple-touch-icon.png":
            h = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "SolarFinder", "IconPng.h")).read()
            return self.send(bytes(map(int, h[h.index("{") + 1:h.index("}")].replace("\n", "").strip(" ,").split(","))), "image/png")
        if u.path == "/status":
            return self.send(json.dumps(scene(state["scene"])).encode(), "application/json")
        if u.path == "/snap.jpg":
            return self.send(snap(scene(state["scene"])), "image/jpeg")
        if u.path == "/mainsub":
            return self.send(mainsub(scene(state["scene"])), "application/octet-stream")
        if u.path == "/scan":  # pretend scans: a moment of "busy", then a result
            what = q.get("what", "wifi")
            if "start" in q: SCANS[what] = time.time()
            busy = time.time() - SCANS.get(what, 0) < (1.5 if what == "wifi" else 4)
            if what == "wifi":
                r = {"busy": busy, "err": "", "items": [] if busy else [
                    {"ssid": "ASIAIR_1234", "rssi": -48, "lock": True}, {"ssid": "HomeWiFi", "rssi": -61, "lock": True},
                    {"ssid": "HomeWiFi-Guest", "rssi": -70, "lock": False}, {"ssid": "NextDoor", "rssi": -83, "lock": True}]}
            else:
                pct = min(100, int((time.time() - SCANS.get(what, 0)) / 4 * 100))
                hits = [{"kind": 2, "addr": "192.168.1.60", "port": 4400, "gw": False},
                        {"kind": 1, "addr": "192.168.1.20", "port": 11111, "gw": False}]  # an ASIAIR and a PC: the page lists both
                r = {"busy": busy, "pct": pct, "err": "", "net": "HomeWiFi", "items": [] if busy else hits}
            return self.send(json.dumps(r).encode(), "application/json")
        if u.path == "/mock":
            state["scene"] = q.get("scene", "idle"); log("(preview) scene " + state["scene"])
            return self.send(b"ok", "text/plain")
        if u.path == "/cmd":
            c = q.get("do", ""); cur = state["scene"]
            if c == "pctest": state["tested"] = time.time()
            if q.get("filters") == "1": BASE["filtersOff"] = False; BASE["filtersOk"] = True
            if c == "start" and q.get("body"):
                state["scene"] = "night:" + q["body"]
            elif c == "stop" and (cur.startswith("night:") or cur in ("moon", "moonhold")):
                state["scene"] = "idle"; BASE["filtersOff"] = True; BASE["filtersOk"] = False
            elif c == "start":
                state["scene"] = "setupfind" if cur == "linked" else "finding" if cur in ("pc", "idle", "asiair") else cur
            elif c == "stop":
                state["scene"] = "idle" if cur in ("finding", "centring", "holding", "calibrating", "waiting", "found") else cur
            elif c == "settarget" and cur == "setup":
                state["scene"] = "idle"
            elif c == "resettarget":
                state["scene"] = "setup"
            elif c == "safetyok":
                BASE["safety"] = True
            log(f"(preview) cmd {c} {q}")
            return self.send(b"ok", "text/plain")
        if u.path == "/set":
            log(f"(preview) set {q}")
            if "use" in q: BASE["useSet"] = True; BASE["visual"] = q.get("use") == "1"
            if "wssid" in q and state["scene"] == "setup": state["scene"] = "joined"
            if "drive" in q and state["scene"] == "joined": state["scene"] = "linked"; return self.send(b"ok", "text/plain")
            if q.get("drive") == "1": state["scene"] = "pc"
            if q.get("drive") == "2": state["scene"] = "asiair"
            if q.get("drive") == "3": state["scene"] = "indi"
            return self.send(b"ok", "text/plain")
        self.send(b"not found", "text/plain", 404)

ap = argparse.ArgumentParser(); ap.add_argument("--port", type=int, default=8765)
a = ap.parse_args()
print(f"Preview on http://localhost:{a.port}/  (scenes: /mock?scene=...)", flush=True)
ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()
