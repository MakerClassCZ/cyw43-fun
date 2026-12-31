"""Checks a board that runs examples/monitor: python tests/board.py PORT [part ...]   parts: bus run radio rx play clocks cycles hang bt btclock hci program
bt and program need tests/check.c: python tools/chip_build.py --out build tests/check.c
                                   python tools/chip_build.py --out build --name check_bt --bt tests/check.c
                                   python tools/chip_build.py --out build tests/big.c
play needs tests/radio.c: python tools/chip_build.py --out build --radio PICO_SDK_PATH tests/radio.c; the same for rx and tests/rx.c"""

import os, struct, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../python"))
from cyw import *

bad = 0
HERE = os.path.dirname(os.path.abspath(__file__))


def ok(name, good, *info):
    global bad
    bad += not good
    print("ok  " if good else "FAIL", name, *info, flush=True)


def bus(c):
    ok("power up", True, "%.0f ms" % c.up(96))
    i = c.r32("CC_CHIP_ID")
    ok("chip id", i & 0xFFFF == 43439, "0x%08x" % i)
    ram = 0x40000
    d = os.urandom(4096)
    c.write(ram, d)
    ok("memory", c.read(ram, 4096) == d)
    e = 0
    for n in list(range(1, 70)) + [127, 129, 1023]:  # lengths and offsets, neighbours untouched
        a = ram + 4 * (n % 17)
        c.write(ram, bytes(2048))
        c.write(a, d[:n])
        e += c.read(ram, 2048) != bytes(a - ram) + d[:n] + bytes(2048 - n - (a - ram))
    ok("odd lengths", e == 0, e)
    c.write(ram + 0x7FF0, d)
    ok("across the 32 KB window", c.read(ram + 0x7FF0, 4096) == d)
    c.w32(ram, 0x44332211)
    ok(
        "16 bit read",
        (c.r16(ram), c.r16(ram + 2)) == (0x2211, 0x4433),
        hex(c.r16(ram)),
        hex(c.r16(ram + 2)),
    )
    c.w16(ram + 2, 0xBEEF)
    a = c.r32(ram)
    c.w16(ram, 0xCAFE)
    ok("16 bit write", (a, c.r32(ram)) == (0xBEEF2211, 0xBEEFCAFE), hex(a), hex(c.r32(ram)))
    t = time.time()
    [c.r32(ram) for _ in range(200)]
    print("     one read from the PC %.2f ms" % ((time.time() - t) * 5))
    t = time.time()
    c.read(0x10000, 65536)
    print("     memory to the PC %.0f KB/s" % (64 / (time.time() - t)))
    b = c.bench()
    ok("384 KB both ways", b["errors"] == 0, b)
    c.down()
    try:
        c.call(1)
        ok("call while off", False)
    except CywError as e:
        ok("call while off", str(e) == ERR[2], e)


def run(c):
    c.up(96)
    ok(
        "ops",
        c.ops([(R32, "CC_CHIP_ID", 0), (R32, 0xE000ED00, 0)])[1] == 0x412FC230,
        hex(c.chip_r32(0xE000ED00)),
    )
    v = c.chip_r32(0x30000000)
    ok("bad address does not kill the monitor", c.faults == 1 and v == 0xDEADDEAD, hex(v), c.faults)
    c.chip_r32(0x100000)
    print("     0x100000:", c.faults, "fault")
    ok("still alive", c.chip_r16("SOCSRAM_BANK_INDEX") >= 0)
    b = c.box()
    ok("beat grows", c.box()["beat"] > b["beat"], b["mhz"], "MHz")


def tunes(c, mhz):
    try:
        return c.tune(mhz) >= 0
    except CywError:
        return False


def radio(c):
    c.up(96)
    print("     ROM hash 0x%08x" % c.rom_hash())
    t = time.time()
    c.radio()
    ok("the AES of the ROM keeps its numbers", c.r32(0x3C0) == 0x08070A)
    ok("radio start", True, "%.1f ms" % ((time.time() - t) * 1000))
    ok("zero frequency refused", not tunes(c, 0))
    ok("invalid sample counts", c.power(0) == 0 and c.power(65536) == 0)
    e = [f for f in range(2390, 2501, 5) if c.tune(f) < 0]
    ok("tune 2390 to 2500", not e, e)
    e = [f for f in range(2310, 2861, 2) if not tunes(c, f)]
    ok("tune 2310 to 2860", not e, e)
    e = [f for f in (1000, 1600, 1740, 1860, 2100, 2220, 2920, 3040, 3180, 3400) if tunes(c, f)]
    ok("an error outside of the range", not e, e)
    c.tune(2500)
    ok(
        "field by name",
        c.get("RADIO_LO_STATUS.LOCKED") == 1 and c.lo("RADIO_LO_MHZ") == 2500,
        c.lo("RADIO_LO_MHZ"),
    )
    c.tune(2500)
    import numpy as np

    p = []
    for g in range(24, 33, 2):
        c.gain(g)
        p.append(10 * np.log10(np.median([c.power() for _ in range(15)]) + 1e-9))
    s = np.diff(p[1:]) / 2
    ok("gain 3 dB a step", all(2.2 < x < 3.8 for x in s), [round(float(x), 1) for x in p])
    x = [c.power(20000) for _ in range(10)]
    ok("power meter ends in time", min(x) > 0, [round(float(i), 1) for i in x])
    c.gain(None)
    x = [c.busy(-110), c.busy(-30)]
    ok("busy channel by level", x[0] > 0.9 and x[1] < 0.5, x)
    c.gain(24)
    x = [c.capture() for _ in range(3)]
    ok(
        "samples",
        all(len(i) == 8192 and i.std() > 1 for i in x),
        [round(float(i.std()), 1) for i in x],
    )
    n = {}
    for f in (2412, 2437, 2462):
        c.tune(f)
        n[f] = sum(c.capture(26, 4096, 0.12) is not None for _ in range(12))
    ok("stop at a frame (needs Wi-Fi around)", sum(n.values()) > 0, n)
    c.tune(2412)
    r = []  # 1 Mb/s frames repeat a pattern every 1 us = 20 samples if tuning and sample rate are right
    for _ in range(40):
        x = c.capture(26, 2000, 0.12)
        if x is None:
            continue
        x = x[-4500:-500]
        x = x - x.mean()
        a = [
            np.sum(abs((x[k : 4000 - 200 + k] * np.conj(x[:3800])).reshape(-1, 20).sum(1)))
            / np.sum(abs(x[:3800]) ** 2)
            for k in (20, 30)
        ]
        r.append(a)
    if r:
        m = np.median(r, 0)
        ok(
            "1 us pattern in frames",
            m[0] > 1.5 * m[1],
            "%d frames, 20 samples %.2f, 30 samples %.2f" % (len(r), *m),
        )


def play(c):
    import numpy as np

    c.up(160)
    p = c.load(os.path.join(HERE, "../build/radio.bin"))
    ok("start", p.setup(2440, timeout=2) > 0)
    n = p.moves()
    ok("ring at 40 MS/s", 195 < n < 215, "%d samples in 5 us" % n)

    def seen(n):
        w = np.frombuffer(p.read("seen"), "<u4")[:n]
        s = lambda v: ((v & 0x1FFF).astype(np.int32) ^ 0x1000) - 0x1000
        return s(w) + 1j * s(w >> 13)

    def spectrum(narrow, step):  # dB at 0.5 to 1, 5 and 9 MHz from the middle, the quietest of some
        r = []
        for _ in range(30):
            p.ring(narrow, step)
            x = seen(8192).reshape(-1, 256)
            y = (abs(np.fft.fft((x - x.mean()) * np.hanning(256))) ** 2).mean(0)
            f = abs(np.fft.fftfreq(256, 1 / 40))
            r.append([y[(f > a) & (f < b)].mean() for a, b in ((0.5, 1), (4.7, 5.3), (8.7, 9.3))])
        q = 10 * np.log10(np.min(r, 0))
        return q[1:] - q[0]

    a, b, d = spectrum(False, 28), spectrum(True, 5), spectrum(False, 28)
    ok("narrow filter", all(b - a < (-10, -14)), a.round(1), b.round(1))
    ok("and off again", all(abs(d - a) < 3), d.round(1))
    for t in ((2, 6), (-3, 5), (4, -4)):
        e = p.tones(*t)
        x = seen(4096)
        m = []
        for part in (x[200:1200], x[-1000:]):
            y = abs(np.fft.fft(part * np.hanning(1000)))
            k = int(np.argmax(y))
            m.append(
                (-np.fft.fftfreq(1000, 1 / 80)[k], (y[k - 2 : k + 3] ** 2).sum() / (y**2).sum())
            )
        ok(
            "two tones, %g and %g MHz" % (t[0] / 1.6, t[1] / 1.6),
            e == 0 and all(abs(m[i][0] - t[i] / 1.6) < 0.1 and m[i][1] > 0.95 for i in (0, 1)),
            [(round(float(f), 2), round(float(q), 3)) for f, q in m],
        )
    p.setup(2390, timeout=2)
    ok("not outside the band", p.tones(1, 2) == -21)
    c.up(96)


def rx(c):
    c.up(160)
    p = c.load(os.path.join(HERE, "../build/rx.bin"))
    heard = lost = 0
    for channel in (1, 6, 11):
        p.listen(channel, 2000, timeout=4)
        good, wrong, never, us, longest = struct.unpack("<5I", p.read("result"))
        us /= max(good + wrong, 1)
        print("     channel %d: %d good, longest %d, %d wrong, %d us" % (channel, good, longest, wrong, us))
        heard, lost = heard + good, lost + never
    ok("long frames through the DMA (needs Wi-Fi around)", heard and not lost, lost, "never came")


def clocks(c):
    for m in (80, 96, 120, 137, 160, 192):
        t = c.up(m)
        a = c.chip_r32(0xE0001004)
        t0 = time.perf_counter()
        time.sleep(0.5)
        b = c.chip_r32(0xE0001004)
        real = ((b - a) & 0xFFFFFFFF) / (time.perf_counter() - t0) / 1e6
        c.radio()
        ok(
            "%d MHz" % m,
            abs(real / m - 1) < 0.02,
            "measured %.1f" % real,
            "up %.0f ms" % t,
            "radio ok",
        )
        c.tune(2437)
        c.gain(20)
        q = min(abs(c.capture(0, 4096)).mean() for _ in range(8))
        ok("quiet receiver at %d MHz" % m, 1 < q < 60, "%.0f" % q)
    try:
        c.up(200)
        ok("200 MHz refused", False)
    except CywError as e:
        ok("200 MHz refused", True, e)


def cycles(c, n=40):
    e = 0
    t = []
    for i in range(n):
        try:
            t.append(c.up(96 if i & 1 else 160))
            c.radio()
            c.tune(2412)
        except CywError as x:
            e += 1
            print("    ", i, x)
    ok("%d power cycles with radio" % n, e == 0, "%.0f to %.0f ms" % (min(t), max(t)))


def hang(c):
    c.up(96)
    try:
        c.chip_r16("MAC_PHY_VERSION")
        ok("MAC in reset stops the chip", False, "it answered")
    except CywError as e:
        ok("MAC in reset stops the chip", str(e) == ERR[8], e)
    c.up(96)
    for name, f in (  # the MAC is in reset, that blocks the bus
        ("read", lambda: c.r32(0x18001120)),
        ("then any read", lambda: c.r32("CC_CHIP_ID")),
        ("block", lambda: c.read(0x40000, 64)),
        ("write", lambda: c.w32(0x40000, 1) or c.r32(0x40000)),
    ):
        try:
            ok("blocked bus: " + name, False, f())
        except CywError as e:
            ok("blocked bus: " + name, str(e) == ERR[20], e)
    c.up(96)
    c.radio()
    ok("up again", c.tune(2437) > 0)
    c.up(96)
    c.down()
    try:
        c.r32(0)
        ok("no access when down", False)
    except CywError as e:
        ok("no access when down", True, e)


def bt(c, n=20):
    p = open(os.path.join(HERE, "../build/check_bt.bin"), "rb").read()
    e = 0
    big = p + os.urandom(0x1E000 - len(p))  # leaves 8 KB for its stack
    for i in range(n):
        try:
            c.up(96 if i & 1 else 160)
            c.bt_load(p)
            e += c.bt_call(1, 1, 2, 3, 4) != 10
        except CywError as x:
            e += 1
            print("    ", i, x)
    ok("%d starts of the Bluetooth CPU" % n, e == 0, e)
    a = c.bt_box()["beat"]
    time.sleep(0.2)
    ok("both CPUs run", c.bt_box()["beat"] != a and c.box()["beat"] != c.box()["beat"])
    try:
        c.bt_load(p)
        ok("second program refused", False)
    except CywError as x:
        ok("second program refused", True, x)
    c.up(96)
    c.bt_load(big)
    r = b"".join(
        struct.pack("<I", v)
        for i in range(0, len(big) // 4, 500)
        for v in c.ops(
            [(R32, c.BT + 0x200000 + 4 * j, 0) for j in range(i, min(i + 500, len(big) // 4))]
        )
    )
    n = len(p) + 0x4000  # its variables lie over the start of the filling
    ok("120 KB image arrived", r[:0x400] == big[:0x400] and r[n:] == big[n:])
    ok("and works", c.bt_call(1, 1, 2, 3, 4) == 10)
    v = [c.bt_call(4) for _ in range(200)]
    b = sum(bin(x).count("1") for x in v) / 200
    ok("random numbers", len(set(v)) == 200 and 14.8 < b < 17.2, "%.1f ones of 32" % b)
    c.radio()
    c.tune(2437)
    c.gain(24)
    x = c.capture()
    ok("radio next to it", len(x) == 8192 and x.std() > 1 and c.bt_call(1, 1, 2, 3, 4) == 10)
    ok("the Wi-Fi CPU goes on", c.tune(2412) > 0)


def btclock(c):
    c.up(96)
    p = c.bt_load(os.path.join(HERE, "../build/check_bt.bin"))
    d = os.urandom(120000)
    for m in (24, 72, 96, 120, 48):
        c.bt_set_mhz(m)
        real = p.cycles_in_ms(100) / 1e5
        t0 = time.perf_counter()
        n = p.primes(3, 60000, timeout=10)
        t = time.perf_counter() - t0
        c.write(0x40000, d)
        c.write(0x60000, bytes(len(d)))
        copied = p.dma(1, 0x60000, 0x40000, len(d)) == (m <= 48)  # refused above
        while p.dma_busy(1):
            pass
        copied &= m > 48 or c.read(0x60000, len(d)) == d
        c.write(0x60000, bytes(len(d)))
        p.copy(0x60000, 0x40000, len(d))
        copied &= c.read(0x60000, len(d)) == d
        ticks = p.count_ticks(1000, 200, timeout=3)
        ok(
            "Bluetooth CPU at %d MHz" % m,
            abs(real / m - 1) < 0.01 and n == 6056 and copied and abs(ticks - 200) < 3,
            "measured %.2f, primes %d in %.0f ms, copies %s, ticks %d"
            % (real, n, t * 1e3, copied, ticks),
        )
    e = 0
    for i in range(300):
        c.bt_set_mhz(24 if i & 1 else 120)
        e += p.primes(3, 1000) != 167
    ok("300 jumps between 24 and 120 MHz", e == 0, e)
    c.up(96)


def hci(c, n=6):
    e = 0
    for i in range(n):
        try:
            c.up(96 if i & 1 else 160)
            c.bt_firmware(buffer=(0x70000, 0x20010, 0x2C4A0)[i % 3])
            e += c.hci(0x0C03) != b"\0" or c.hci(0x1001)[:1] != b"\0"
        except CywError as x:
            e += 1
            print("    ", i, x)
    ok("%d starts of the Bluetooth firmware" % n, e == 0, e)
    f = c.hci(0x1003)[1:]
    ok("classic and LE", not f[4] & 0x20 and bool(f[4] & 0x40), f.hex())
    d = os.urandom(200)
    e = sum(
        c.hci(0x0C13, (d[i % 100 :] + bytes(248))[:248]) != b"\0"
        or c.hci(0x0C14)[1:101] != d[i % 100 : i % 100 + 100]
        for i in range(60)
    )
    ok("rings go round, 60 names back", e == 0, e)
    c.hci(0x200B, struct.pack("<BHHBB", 0, 0x30, 0x30, 0, 0))
    c.hci(0x200C, b"\1\0")
    r = {}
    t = time.time()
    c.radio()
    c.tune(2412)
    c.gain(24)
    w = 0
    while time.time() - t < 4:
        c.tune(2412 + 25 * (int(3 * (time.time() - t)) % 3))
        w += c.capture(26, 2000, 0.1) is not None
        for k, p in c.hci_recv():
            if p[0] == 0x3E:
                r[p[6:12]] = r.get(p[6:12], 0) + 1
    ok(
        "LE advertisers (needs some around)",
        len(r) > 0,
        "%d, %d reports" % (len(r), sum(r.values())),
    )
    ok("Wi-Fi frames meanwhile", w > 0, w)
    try:
        c.bt_load(b"\0" * 64)
        ok("own program refused", False)
    except CywError as x:
        ok("own program refused", True, x)


def program(c):
    source = open(os.path.join(HERE, "check.c")).read().splitlines()
    lines = lambda name: [
        "check.c:%d:" % (i + 1) for i, l in enumerate(source) if "LINE " + name in l
    ]
    callers = ["check.c:%d" % (i + 1) for i, l in enumerate(source) if "CALLER bad_deep" in l]
    for bt in (False, True):
        cpu = "Bluetooth CPU:" if bt else "Wi-Fi CPU:"
        path = os.path.join(HERE, "../build", "check_bt.bin" if bt else "check.bin")

        def start():
            c.up(96)
            return c.bt_load(path) if bt else c.load(path)

        if not bt:
            start()  # then a bigger one over it, without a reset
            p = c.load(os.path.join(HERE, "../build/big.bin"))
            ok(cpu + " big program after a small one", p.count(25000) == 25000)
        p = start()
        ok(cpu + " named calls", p.primes(3, 1000) == 167 and p.negative(5) == -5)
        ok(cpu + " a name that start.c uses too", p.start(4) == 5)
        v = p.mix(1.5, -3, True, 1000)
        ok(cpu + " float, int8_t, bool, uint16_t", v == -1004, v)
        p.fill(5000)
        d = struct.unpack("<5000I", c.read(0x40000, 20000))
        ok(cpu + " shared memory", all(v == i * 3 + 1 for i, v in enumerate(d)))
        if not bt:
            ok(cpu + " variable", struct.unpack("<4I", p.read("table")) == (10, 20, 30, 40))
        t = p.log()
        ok(cpu + " printf in cyw_setup()", t == "hello from %d MHz\n" % (48 if bt else 96), repr(t))
        p.formats()
        t = p.log()
        want = (
            "-7    42|42   |-0042 +7 4000000000 beef BEEF 00001234\n"
            "c text cu   wide| % -5000000000 123456789abc\n"
            "3.250000 -0.01    0.667| 3 10.0\n"
            "0x00001234 005 " + "0" * 63 + "1\n"
        )
        ok(cpu + " formats", t == want, "" if t == want else t)
        n = [
            p.count_ticks(us, ms, timeout=3) for us, ms in ((100, 100), (1000, 200), (250000, 1100))
        ]
        ok(cpu + " timer", abs(n[0] - 1000) < 4 and abs(n[1] - 200) < 2 and n[2] == 4, n)
        p.sleep_in_loop(1000)
        a = p.tenths()
        t = time.time()
        while time.time() - t < 1:
            p.negative(1)
        n = p.tenths() - a
        p.sleep_in_loop(0)
        ok(cpu + " calls and time while it sleeps", 9 <= n <= 11, n)
        d = os.urandom(0x20000)
        e = 0
        for to, start_, size in (
            (0x60000, 0x40000, 120000),
            (0x60001, 0x40002, 32760),
            (0x60004, 0x40000, 4),
            (0x60003, 0x40000, 1),
            (0x60000, 0x40000, 16380),
            (0x60000, 0x40000, 16384),
        ):
            for how in ("dma", "copy"):
                c.write(0x40000, d)
                c.write(0x60000, bytes(size + 16))
                if how == "copy":
                    p.copy(to, start_, size)
                else:
                    e += not p.dma(1, to, start_, size)
                    while p.dma_busy(1):
                        pass
                o, s = to - 0x60000, start_ - 0x40000
                e += c.read(0x60000, size + 16) != bytes(o) + d[s : s + size] + bytes(16 - o)
        ok(cpu + " DMA and memcpy", e == 0, e)
        ok(cpu + " DMA limits", not p.dma(0, 0x60000, 0x40000, 131044) and not p.dma(0, 0, 0, 0))
        ok(cpu + " busy channel refused", not p.dma_twice())
        while p.dma_busy(0):
            pass
        n = p.dma_own()
        ok(cpu + " DMA in own memory", n == 0, n)
        print("     memcpy of 32000 bytes: %d cycles" % p.copy(0x60000, 0x40000, 32000))
        if bt:
            n = p.dma_sleep()
            ok(cpu + " asleep until the DMA ends", 2000 < n < 40000, "64000 bytes in %d us" % n)
        p.many(200)
        t = p.log()
        ok(cpu + " too much text", "lost" in t and t.endswith("line 198\nline 199\n"))
        try:
            p.slow(300, timeout=0.05)
            ok(cpu + " slow call", False)
        except CywError as x:
            ok(cpu + " slow call", str(x) == ERR[8], x)
        for f, a, why in (
            ("bad_read", (), "0x30000000"),
            ("bad_deep", (), "called from " + ", ".join(callers)),
            ("bad_write", (), "nothing answers at"),
            ("divide", (1, 0), "division"),
            ("bad_jump", (), "called from"),
            ("bad_handler", (), "nothing answers at"),
        ):
            p = start()
            try:
                getattr(p, f)(*a)
                ok("%s %s" % (cpu, f), False, "no crash")
            except CywError as x:
                ok(
                    "%s %s" % (cpu, f),
                    any(l in str(x) + ":" for l in lines(f)) and why in str(x),
                    x,
                )
        if bt:
            ok("the Wi-Fi CPU goes on", c.call(8) != 0)
    c.up(96)


if __name__ == "__main__":
    c = Chip(sys.argv[1])
    for p in sys.argv[2:] or "bus run radio rx play clocks cycles hang bt btclock hci program".split():
        print("--", p, flush=True)
        globals()[p](c)
    print("ALL OK" if not bad else "%d FAILED" % bad)
    sys.exit(bad > 0)
