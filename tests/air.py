"""Two boards that run examples/monitor, a metre or less apart: python tests/air.py PORT PORT
Each sends tones at 0 dBm on 2450 MHz, some 2 s in all, and the other one listens. Needs build/radio.bin, see board.py"""

import os, sys, threading, time
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../python"))
from cyw import *

bad = 0


def ok(name, good, *info):
    global bad
    bad += not good
    print("ok  " if good else "FAIL", name, *info, flush=True)


def fresh(c):  # power off and on
    c.up(160)
    p = c.load(os.path.join(HERE, "../build/radio.bin"))
    p.setup(2450, timeout=2)
    return p


def ring(p, narrow, step):
    p.ring(narrow, step)
    w = np.frombuffer(p.read("seen"), "<u4")
    s = lambda v: ((v & 0x1FFF).astype(np.int32) ^ 0x1000) - 0x1000
    x = s(w) + 1j * s(w >> 13)
    return x - x.mean()


def peak(x, mhz=None):  # the strongest line, or that near mhz: where, dB
    y = abs(np.fft.fft(x * np.hanning(len(x)))) ** 2
    f = np.fft.fftfreq(len(x), 1 / 40)
    k = int(np.argmax(y * (abs(f) > 0.2 if mhz is None else abs(f - mhz) < 0.1)))  # the carrier leaks
    return f[k], 10 * np.log10(y[max(k - 3, 0) : k + 4].sum())


def heard(tx, rx, turns, *how, size=950):  # rings while the tone is on air
    t = threading.Thread(target=lambda: tx.on_air(turns, 60 * len(how), size, timeout=3))
    t.start()
    time.sleep(0.02)
    x = [ring(rx, *h) for h in how]
    t.join()
    return x


def plan(x, order):  # share of the energy that fits the segments, at the best shift
    c = []
    for k in range(8):
        s = np.cumsum(np.append(0, x * np.exp(-2j * np.pi * (k + 1) * np.arange(len(x)) / 40)))
        c.append(abs(s[40:] - s[:-40]) ** 2 / 40)
    c = np.array(c)
    e = np.cumsum(np.append(0, abs(x) ** 2))
    e = e[40:] - e[:-40] + 1
    best = 0
    for s in range(-87 * 40, len(e) - 40 * 40, 2):
        i = s + np.arange(128) * 40
        m = (i >= 0) & (i < len(e))
        best = max(best, np.median(c[order[m], i[m]] / e[i[m]]))
    return best


def segments(tx, rx):
    order = np.random.randint(0, 8, 128).astype(np.uint8)
    late = []
    tx.power(0)
    t = threading.Thread(target=lambda: late.append(tx.many(order.tobytes(), 2400, timeout=3)))
    t.start()
    time.sleep(0.02)
    x = [ring(rx, False, 22) for _ in range(8)]
    t.join()
    fit = [max(plan(x, order), plan(x.conj(), order)) for x in x]
    ok(
        "1 us segments",
        late == [0] and sum(f > 0.7 for f in fit) >= 4,  # others may be on air too
        "late %s, fit" % late,
        " ".join("%.2f" % f for f in fit),
    )


boards = [Chip(p) for p in sys.argv[1:3]]
for a, b, name in ((0, 1, "first to second"), (1, 0, "second to first")):
    print("--", name)
    rx = fresh(boards[b])
    quiet = lambda: min(ring(rx, True, 2).std() for _ in range(5))
    for turns in (2, -3):
        tx = fresh(boards[a])  # so sending is the first thing it does
        before = quiet()
        (x,) = heard(tx, rx, turns, (True, 2))
        after = quiet()
        f = peak(x)[0]
        ok("tone at %+.2f MHz" % (turns / 1.6), abs(f - turns / 1.6) < 0.1, "%+.3f" % f)
        ok("silent afterwards", after < 2 * before + 10, "%.0f, before %.0f" % (after, before))
    segments(tx, rx)
    r = {}
    for turns in (1, -1, 5, -5, 8, -8, 14, -14):
        x = heard(tx, rx, turns, (True, 3), (False, 22), size=120)  # more is too much for the input
        r[turns] = [peak(y, turns / 1.6)[1] for y in x]
    less = {
        t: np.mean([[r[s][k] - r[s * t][k] for k in (0, 1)] for s in (1, -1)], 0)
        for t in (5, 8, 14)
    }
    less = {t: v[0] - v[1] for t, v in less.items()}  # what the transmitter does itself is in both
    ok(
        "narrow filter",
        all(abs(less[t] - w) < 2 for t, w in ((5, 12), (8, 16), (14, 20))),
        ", ".join("%.1f dB at %.1f MHz" % (v, t / 1.6) for t, v in less.items()),
    )
for c in boards:
    c.up(96)
print("%d FAILED" % bad if bad else "all ok")
sys.exit(bad > 0)
