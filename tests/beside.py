"""A program next to the Wi-Fi firmware: python tests/beside.py PORT settings.toml [part ...]   parts: alone join udp load
The board runs tests/beside. settings.toml has CIRCUITPY_WIFI_SSID and CIRCUITPY_WIFI_PASSWORD; they are only passed on."""

import os, socket, statistics, sys, threading, time, tomllib
import serial

bad = 0


def ok(name, good, *info):
    global bad
    bad += not good
    print("ok  " if good else "FAIL", name, *info, flush=True)


class Board:
    def __init__(b, port):
        b.s = serial.Serial(port, 115200, timeout=0.02)
        b.s.reset_input_buffer()

    def ask(b, letters, limit=30, quiet=False, end="END"):
        global bad
        b.s.write(letters)
        d, t = b"", time.time()
        while end.encode() not in d or not d.endswith(b"\n"):
            if time.time() - t > limit or d.count(b"cyw43-fun:") > 3:
                ok("the board answers", False, d[-600:].decode(errors="replace"))
                sys.exit(1)
            d += b.s.read(max(1, b.s.in_waiting))
        d = d.decode(errors="replace").replace("\r", "")
        bad += d.count("FAIL")
        if not quiet:
            print("".join("  " + l + "\n" for l in d.splitlines() if not l.startswith("END")), end="", flush=True)
        return d

    def state(b):
        v = [l for l in b.ask(b"s", quiet=True).splitlines() if l.startswith("seen")][0].split()
        return {k: int(x) for k, x in zip(v[::2], v[1::2])}


def udp(ip, n, size, wait=0.5):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(wait)
    t, good = [], 0
    for i in range(n):
        d = i.to_bytes(4, "big") + os.urandom(size - 4)
        t0 = time.perf_counter()
        s.sendto(d, (ip, 7777))
        try:
            while True:
                r = s.recv(2000)
                if r[:4] == d[:4]:
                    good += r == d
                    t.append((time.perf_counter() - t0) * 1000)
                    break
        except OSError:  # nothing, or the Pico says that the port is closed
            pass
    return good, statistics.median(t) if t else 0


def speed(ip, way, secs=4):
    s = socket.create_connection((ip, 5001), 5)
    s.settimeout(5)
    s.send(way)
    t, n = time.time(), 0
    while time.time() - t < secs:
        n += s.send(bytes(16384)) if way == b"D" else len(s.recv(65536))
    s.close()
    return n / (time.time() - t) / 1000


def main():
    b = Board(sys.argv[1])
    parts = sys.argv[3:] or "alone join udp load".split()
    b.ask(b"=", quiet=True)
    if "alone" not in parts:
        b.ask(b"i", quiet=True)
    ip = None
    for p in parts:
        print("--", p, flush=True)
        if p == "alone":
            if "FAIL" in b.ask(b"0"):
                sys.exit("alone needs a board that has just started: flash or reset it")
            b.ask(b"i")
            b.ask(b"a")
            b.ask(b"b")
            b.ask(b"n")
            b.ask(b"c", 50)
        if p == "join":
            c = tomllib.load(open(sys.argv[2], "rb"))
            d = b.ask(b"j" + c["CIRCUITPY_WIFI_SSID"].encode() + b"\n" + c["CIRCUITPY_WIFI_PASSWORD"].encode() + b"\n", 40)
            ip = d.split("ip ")[1].split()[0]
            b.ask(b"x", quiet=True)
            b.ask(b"r", quiet=True)
            print("    ", b.state())
        if p == "udp":
            for size in (16, 512, 1400):
                r = udp(ip, 100, size)
                ok("%d bytes answered by the chip" % size, r[0] >= 98, "%d of 100, %.1f ms" % r)
            b.ask(b"z", 1, quiet=True, end="asleep")
            r = udp(ip, 100, 64)
            ok("while the Pico is stopped", r[0] >= 98, "%d of 100, %.1f ms" % r)
            b.ask(b"", 5, quiet=True)
            b.ask(b"x", quiet=True)
            ok("stopped: no answer", udp(ip, 5, 64, 0.2)[0] == 0)
            b.ask(b"r")
            ok("started again", udp(ip, 20, 64)[0] >= 19)
        if p == "load":
            for name, key in (("no program", b"x"), ("chip idle", b"r"), ("chip counts primes", b"p")):
                b.s.write(key)
                time.sleep(0.3)
                b.s.reset_input_buffer()
                print("     %s: to the board %.0f, from the board %.0f KB/s" % (name, speed(ip, b"D"), speed(ip, b"U")), flush=True)
    print("ALL OK" if not bad else "%d FAILED" % bad)
    sys.exit(bad > 0)


main()
