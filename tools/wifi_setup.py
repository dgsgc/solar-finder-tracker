#!/usr/bin/env python3
"""Gives the finder its WiFi over the USB lead, from a Mac or a Linux computer. Your computer stays on its own network.

    python3 wifi_setup.py            # lists the networks the finder can see, asks which one and its password
    python3 wifi_setup.py --list     # only lists them
    python3 wifi_setup.py --name "My WiFi"   # one that isn't in range here

Needs firmware 0.9.5 or later (SolarFinder/Improv.ino) and nothing to install. The password shows as dots and isn't kept here.
"""
import argparse, glob, os, select, sys, termios, time, tty

STATE, ERROR, RPC, RESULT = 1, 2, 3, 4
WIFI, INFO, SCAN = 1, 3, 4


def packet(cmd, data=b""):
    body = bytes([cmd, len(data)]) + data
    p = b"IMPROV\x01" + bytes([RPC, len(body)]) + body
    return p + bytes([sum(p) & 255]) + b"\n"


def wifi_data(name, password):
    n, p = name.encode(), password.encode()
    if not 1 <= len(n) <= 32 or len(p) > 64:
        raise ValueError("the name must be 1 to 32 bytes and the password at most 64")
    return bytes([len(n)]) + n + bytes([len(p)]) + p


def take(buf):
    """Takes the first whole packet out of buf (a bytearray): (type, data), or None."""
    while True:
        i = buf.find(b"IMPROV\x01")
        if i < 0:
            del buf[:-6]
            return None
        if len(buf) < i + 9 or len(buf) < i + 10 + buf[i + 8]:
            return None
        end = i + 9 + buf[i + 8]
        ok = sum(buf[i:end]) & 255 == buf[end]
        got = buf[i + 7], bytes(buf[i + 9:end])
        del buf[:end + 1 if ok else i + 7]
        if ok:
            return got


def strings(data):
    out, i = [], 2
    while i < len(data):
        out.append(data[i + 1:i + 1 + data[i]].decode("utf-8", "replace"))
        i += 1 + data[i]
    return out


def ask_password(name):
    """Reads the password, showing a dot for each character. WiFi passwords are 8 to 63 characters."""
    fd = sys.stdin.fileno()
    while True:
        print(f"Password for {name} (a dot shows for each character): ", end="", flush=True)
        old, typed = termios.tcgetattr(fd), b""
        try:
            tty.setcbreak(fd)
            while True:
                c = os.read(fd, 1)
                if c in (b"\r", b"\n", b""):
                    break
                if c in (b"\x7f", b"\x08"):
                    if typed:
                        typed = typed.decode("utf-8", "ignore")[:-1].encode()
                        print("\b \b", end="", flush=True)
                elif c >= b" ":
                    typed += c
                    if c < b"\x80" or c >= b"\xc0":  # one dot per character, not per byte
                        print("•", end="", flush=True)
        finally:
            termios.tcsetattr(fd, termios.TCSADRAIN, old)
            print()
        if 8 <= len(typed) <= 63:
            return typed.decode()
        print(f"That was {len(typed)} characters; a WiFi password has 8 to 63. Try again, or press Ctrl+C to stop.")


class Finder:
    def __init__(self, port):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.fd)
        a = termios.tcgetattr(self.fd)
        a[4] = a[5] = termios.B115200
        a[2] &= ~termios.HUPCL
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        self.buf = bytearray()

    def send(self, cmd, data=b""):
        os.write(self.fd, packet(cmd, data))

    def read(self, seconds):
        end = time.time() + seconds
        while True:
            got = take(self.buf)
            if got:
                return got
            left = end - time.time()
            if left <= 0:
                return None
            if select.select([self.fd], [], [], left)[0]:
                self.buf += os.read(self.fd, 512)

    def info(self):
        for _ in range(5):
            self.send(INFO)
            end = time.time() + 2
            while time.time() < end:
                r = self.read(end - time.time())
                if r and r[0] == RESULT and r[1][0] == INFO:
                    return strings(r[1])
        return None

    def scan(self):
        self.send(SCAN)
        nets = {}
        while True:
            r = self.read(20)
            if not r or r[0] == ERROR and r[1] != b"\0":
                sys.exit("The finder couldn't search for networks. Is it stopped? Try again.")
            if r[0] == RESULT and r[1][0] == SCAN:
                s = strings(r[1])
                if not s:
                    return sorted(nets.items(), key=lambda x: -x[1][0])
                if s[0] not in nets or int(s[1]) > nets[s[0]][0]:
                    nets[s[0]] = (int(s[1]), s[2] == "YES")

    def join(self, name, password):
        self.send(WIFI, wifi_data(name, password))
        end = time.time() + 40
        while time.time() < end:
            r = self.read(end - time.time())
            if r and r[0] == RESULT and r[1][0] == WIFI:
                return strings(r[1])[0]
            if r and r[0] == ERROR and r[1] != b"\0":
                return None
        return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--name")
    a = ap.parse_args()
    ports = [a.port] if a.port else glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/ttyACM*")
    if len(ports) != 1:
        sys.exit("Plug the finder into this computer's USB." if not ports else "More than one USB device: choose with --port " + " | ".join(ports))
    f = Finder(ports[0])
    info = f.info()
    if not info:
        sys.exit("No answer. Is it the finder, with firmware 0.9.5 or later?")
    print(f"{info[0]}, firmware {info[1]}")
    name, lock = a.name, True
    if not name:
        print("Looking for WiFi networks…")
        nets = f.scan()
        for i, (n, (rssi, _)) in enumerate(nets, 1):
            print(f"  {i:2}. {n}  ({'strong' if rssi > -60 else 'fair' if rssi > -72 else 'weak'}, {rssi} dBm)")
        if a.list:
            return
        pick = input("Number, or type a name that isn't listed: ").strip()
        if pick.isdigit() and 1 <= int(pick) <= len(nets):
            name, (_, lock) = nets[int(pick) - 1]
        elif pick:
            name = pick
        else:
            return
    password = ask_password(name) if lock else ""
    print("Joining, up to 40 s…")
    url = f.join(name, password)
    if url:
        print(f"Joined and saved. Open http://sft.local or {url}")
    else:
        sys.exit("It couldn't join. If that WiFi reaches here, the password is probably wrong and nothing was changed.\n"
                 "If it's out of range or very weak here (a garden WiFi, say), it's saved and the finder joins it when it gets there.")


if __name__ == "__main__":
    main()
