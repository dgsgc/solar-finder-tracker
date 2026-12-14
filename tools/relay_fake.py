#!/usr/bin/env python3
"""A stand-in for Astro Rig Monitor's ASIAIR relay, to test the finder's relay discovery (9 Dec 2026).

    python3 tools/relay_fake.py 192.168.1.50 [--http 18080] [--relay 14401]

- Announces "_arm._tcp" over Bonjour (macOS dns-sd) on the --http port, as the monitor does.
- Answers GET /api/relay with [{"rig": "test", "asiair": "<ip>", "4400": <relay port>}] (the monitor's format).
- Passes bytes both ways unchanged between the relay port and the ASIAIR's port 4400, one ASIAIR socket
  per client, and prints what goes through (so you can see the finder's commands).

With the finder's relay setting empty (automatic), its log should say "Found Astro Rig Monitor's relay for the
ASIAIR at <this Mac>:<relay port>", and the Mount line "via Astro Rig Monitor's relay". Stop this script and
reconnect: the finder should go to the ASIAIR directly. Don't run it next to the real monitor's relay for the
same ASIAIR (the finder takes the first monitor that answers).
"""
import argparse, json, signal, socket, subprocess, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ap = argparse.ArgumentParser()
ap.add_argument("asiair")
ap.add_argument("--http", type=int, default=18080)
ap.add_argument("--relay", type=int, default=14401)
a = ap.parse_args()


class H(BaseHTTPRequestHandler):
    def log_message(self, *x): pass
    def do_GET(self):
        if self.path.split("?")[0] != "/api/relay":
            self.send_response(404); self.end_headers(); return
        body = json.dumps([{"rig": "test", "asiair": a.asiair, "4400": a.relay}]).encode()
        self.send_response(200); self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
        print(f"/api/relay asked by {self.client_address[0]}", flush=True)


def pipe(src, dst, tag):
    try:
        while True:
            d = src.recv(4096)
            if not d: break
            for line in d.decode(errors="replace").splitlines():
                if line.strip(): print(f"{tag} {line[:160]}", flush=True)
            dst.sendall(d)
    except OSError:
        pass
    finally:
        for s in (src, dst):
            try: s.shutdown(socket.SHUT_RDWR)
            except OSError: pass


def relay():
    srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", a.relay)); srv.listen(8)
    while True:
        c, addr = srv.accept()
        try:
            up = socket.create_connection((a.asiair, 4400), timeout=4); up.settimeout(None)
        except OSError as e:
            print(f"client {addr[0]}: can't reach the ASIAIR ({e})", flush=True); c.close(); continue
        print(f"client {addr[0]} -> ASIAIR {a.asiair}:4400", flush=True)
        threading.Thread(target=pipe, args=(c, up, f"{addr[0]} >"), daemon=True).start()
        threading.Thread(target=pipe, args=(up, c, f"{addr[0]} <"), daemon=True).start()


threading.Thread(target=relay, daemon=True).start()
reg = subprocess.Popen(["dns-sd", "-R", "SFT relay test", "_arm._tcp", "local", str(a.http), "relay=1"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
signal.signal(signal.SIGTERM, lambda *x: (reg.terminate(), sys.exit(0)))
print(f"Relay for {a.asiair}:4400 on port {a.relay}; /api/relay on port {a.http}; announced as _arm._tcp. Ctrl-C stops.", flush=True)
try:
    ThreadingHTTPServer(("0.0.0.0", a.http), H).serve_forever()
except KeyboardInterrupt:
    pass
finally:
    reg.terminate()
