# SPDX-License-Identifier: MIT
"""Test of examples/elrs on a PC: the LoRa decoder, the checksum and the hop tracking, with made-up data.
Needs gcc (or CC) and nothing else:  python tests/elrs.py"""

import cmath, ctypes, json, os, pathlib, random, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
SOURCE = HERE.parent / "examples" / "elrs"
RATES = {6: (6, 14, 2, 22, 4), 7: (7, 12, 0, 21, 4), 5: (5, 12, 2, 20, 2)}  # as lora_rate_t
DONE, LOST = 6, 7


class Rate(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint8) for n in ("sf", "preamble", "extra", "payload", "check_bits")]


class Lora(ctypes.Structure):  # the public part
    _fields_ = [
        ("rate", Rate),
        ("state", ctypes.c_int),
        ("offset", ctypes.c_int),
        ("inverted", ctypes.c_bool),
        ("away", ctypes.c_bool),
        ("quality", ctypes.c_int),
        ("strength", ctypes.c_int),
        ("packet", ctypes.c_uint8 * 8),
        ("margin", ctypes.c_int),
        ("private", ctypes.c_uint8 * 8192),
    ]


class Elrs(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_int),
        ("channel", ctypes.c_uint8),
        ("time", ctypes.c_uint32),
        ("private", ctypes.c_uint8 * 40000),
    ]


def signal(symbols, rate, offset, start, inverted, noise, rng):
    """Phase of a packet at any time, in chips; offset of the carrier in bins"""
    sf, preamble, extra = rate[:3]
    N = 1 << sf
    chirps = [(1, 0)] * preamble + [(1, 8), (1, 16)] + [(-1, 0)] * 2 + [(-1, None)]
    chirps += [(1, 1)] * extra + [(1, s) for s in symbols]
    begins, at = [], start
    for way, s in chirps:
        begins.append((at, way, s or 0))
        at += N / 4 if s is None else N
    end = at

    def sample(t):
        v = complex(rng.gauss(0, noise), rng.gauss(0, noise))
        if start <= t < end:
            k = min(int((t - start) / N), len(begins) - 1)
            while k + 1 < len(begins) and begins[k + 1][0] <= t:
                k += 1
            begin, way, s = begins[k]
            c = (t - begin + s) % N
            turn = way * (c * c / (2 * N) - c / 2)
            v += 1000 * cmath.exp(2j * cmath.pi * ((-turn if inverted else turn) + offset * t / N))
        return v

    return sample, end


def receive(lib, rate, sample, end, expect=None):
    lora, N = Lora(), 1 << rate[0]
    lib.lora_init(ctypes.byref(lora), ctypes.byref(Rate(*rate)))
    at = 0.0
    if expect:
        at, offset, inverted, late = expect
        lib.lora_expect(ctypes.byref(lora), int(offset * 256), ctypes.c_bool(inverted), ctypes.c_bool(late))
    while at < end + 2 * N:
        x = (ctypes.c_int16 * (2 * N))()
        for n in range(N):
            v = sample(at + n)
            x[2 * n], x[2 * n + 1] = int(v.real), int(v.imag)
        at += lib.lora_window(ctypes.byref(lora), x) / 256
        if lora.state == DONE:
            return bytes(lora.packet), at - end
    return None, 0


def test_decoder(lib, data):
    rng, count = random.Random(3), 0
    for k, c in enumerate(data["coding"]):
        rate, N = RATES[c["sf"]], 1 << c["sf"]
        packet, inverted = bytes.fromhex(c["packet"]), bool(k & 1)
        offset, start = rng.uniform(-0.12, 0.12) * N, 2.5 * N + rng.random() * N
        sample, end = signal(c["symbols"], rate, offset, start, inverted, 500, rng)
        got, off = receive(lib, rate, sample, end)
        assert got == packet and abs(off) < 1, ("search", c, got, off)
        for late in False, True:
            early = rng.uniform(-0.3, 1.0 if late else 0.3) * N
            known = start - early, -offset if inverted else offset, inverted, late
            got, off = receive(lib, rate, sample, end, known)
            assert got == packet and abs(off) < 1, ("expected", late, early / N, c, got, off)
        count += 1
    print(count, "packets decoded, searched for and expected")


def test_packets(lib, data):
    ident = bytes([0]) + bytes.fromhex(data["checksum"]["id_bytes_4_5"])
    for p in data["checksum"]["packets"]:
        packet = bytes.fromhex(p["packet"])
        assert lib.elrs_check(packet, ident, p["slot"])
        assert not lib.elrs_check(bytes([packet[0], packet[1] ^ 1]) + packet[2:], ident, p["slot"])
    order = ctypes.create_string_buffer(240)
    lib.elrs_make_order(bytes.fromhex(data["hop_order"]["id_bytes_2_to_5"]), order)
    assert list(order.raw) == data["hop_order"]["channels"]
    print("checksum and hop order")


def test_hops(lib, loss):
    """A transmitter with a made-up ID that is switched on at any place of the hop order"""
    rng, slowest = random.Random(7), 0
    for _ in range(40):
        ident = bytes(rng.randrange(256) for _ in range(4))
        order = ctypes.create_string_buffer(240)
        lib.elrs_make_order(ident, order)
        e = Elrs()
        lib.elrs_wait(ctypes.byref(e))
        place, n, found, heard, slots = 0, 1, None, 0, 0
        sync = bytearray([2, place, n, 6 << 4 | 2 << 1]) + ident[1:] + b"\0"
        sync = ctypes.create_string_buffer(bytes(sync), 8)
        lib.elrs_seal(sync, ident[1:], 0)
        assert lib.elrs_sync(ctypes.byref(e), sync, 0, 160000)
        now = 0
        while now < 2000:
            lib.elrs_next(ctypes.byref(e))
            now = round(e.time / 160000)
            count = n + now
            p = ctypes.create_string_buffer(bytes([0] + [rng.randrange(256) for _ in range(6)] + [0]), 8)
            lib.elrs_seal(p, ident[1:], count % 4 + 1)
            assert count % 64, "listens in a silent slot"
            far = abs(order.raw[(place + count // 4) % 240] - e.channel)
            leaks = 2 if 0 < far <= 11 else 1 if far == 13 else 0  # ELRS_AWAY, ELRS_UNSURE
            there = (far == 0 or leaks > 0) and rng.random() >= loss
            assert abs(e.time - now * 160000) < 1000, "a late packet moves the time"
            late = 9600 if count % 64 == 1 else 0  # as measured with a transmitter
            assert lib.elrs_result(ctypes.byref(e), p if there else None, now * 160000 + late, leaks) == there
            if e.state == 2 and found is None:
                found = now
            if found is not None and now > found + 100:
                heard, slots = heard + (there and not far), slots + 1
        assert found and heard > slots * (1 - loss) * 0.95, (found, heard, slots)
        slowest = max(slowest, found)
    print("hop order found in at most %.1f s with %d %% of the packets lost" % (slowest * 0.004, loss * 100))


if __name__ == "__main__":
    data = json.loads((HERE / "elrs.json").read_text())
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as out:
        file = os.path.join(out, "elrs.dll" if os.name == "nt" else "elrs.so")
        sources = [str(SOURCE / "lora.c"), str(SOURCE / "elrs.c")]
        subprocess.check_call([os.environ.get("CC", "gcc"), "-O2", "-Wall", "-shared", "-fPIC", "-o", file] + sources)
        lib = ctypes.CDLL(file)
        for f in (lib.elrs_check, lib.elrs_sync, lib.elrs_result):
            f.restype = ctypes.c_bool
        test_packets(lib, data)
        test_hops(lib, 0)
        test_hops(lib, 0.3)
        test_decoder(lib, data)
