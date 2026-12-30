"""Bits of LTE broadcast messages, from soft bits to numbers: MIB, control channel, SIB1.
Section numbers: 3GPP TS 36.211 (channels), 36.212 (codes), 36.213 (sizes), 36.331 (messages).
Soft bits: positive = 0."""

import numpy as np

SI_RNTI = 0xFFFF
WIDTHS = 6, 15, 25, 50, 75, 100  # channel widths in resource blocks of 180 kHz


def gold(c, n):
    """36.211 7.2: scrambling and pilot sequence"""
    a = np.zeros(1600 + n + 31, "u1")
    b = a.copy()
    a[0] = 1
    for i in range(31):
        b[i] = c >> i & 1
    for i in range(1600 + n):
        a[i + 31] = a[i + 3] ^ a[i]
        b[i + 31] = b[i + 3] ^ b[i + 2] ^ b[i + 1] ^ b[i]
    return (a ^ b)[1600 : 1600 + n]


def signs(c, n):
    return 1 - 2.0 * gold(c, n)


def crc(bits, poly, n):
    r = 0
    for x in bits:
        r = (r << 1 & (1 << n) - 1) ^ (poly if r >> (n - 1) ^ int(x) else 0)
    return r


def number(bits):
    return int("0" + "".join(str(int(x)) for x in bits), 2)


def digits(v, n):
    return [v >> i & 1 for i in range(n - 1, -1, -1)]


# ---- convolutional code, 36.212 5.1.3.1 and 5.1.4.2 ----

PERM = [int(f"{(i + 16) % 32:05b}"[::-1], 2) for i in range(32)]  # 1, 17, 9, 25 ... 14, 30
POLY = 0o133, 0o171, 0o165


def interleave(n):
    """reading order of the sub-block interleaver, without the empty places"""
    rows = -(-n // 32)
    i = np.concatenate([np.full(rows * 32 - n, -1), np.arange(n)])
    i = i.reshape(rows, 32)[:, PERM].T.ravel()
    return i[i >= 0]


def conv_order(k):
    return np.concatenate([interleave(k) + k * i for i in range(3)])


def conv(bits):
    """coded bits in the order they are sent"""
    d = [np.roll(np.array(bits), i) for i in range(7)]
    d = [np.bitwise_xor.reduce([d[i] for i in range(7) if g >> (6 - i) & 1]) for g in POLY]
    return np.concatenate(d)[conv_order(len(bits))]


_STATE = np.arange(64)
_FROM = np.stack([_STATE << 1 & 63, _STATE << 1 & 63 | 1])
_OUT = np.array(
    [
        [[1 - 2 * (((s | u << 6) & g).bit_count() & 1) for g in POLY] for u in (0, 1)]
        for s in range(64)
    ]
)


def viterbi(soft):
    """soft[3, k] of a tail-biting code -> k bits"""
    k = soft.shape[1]
    metric, back = np.zeros(64), []
    for t in range(3 * k):  # three times around, the middle one counts
        c = [metric[f] + _OUT[f, _STATE >> 5] @ soft[:, t % k] for f in _FROM]
        choice = np.argmax(c, 0)
        back.append(_FROM[choice, _STATE])
        metric = np.max(c, 0)
        metric -= metric.max()
    s, bits = int(metric.argmax()), []
    for t in range(3 * k - 1, k - 1, -1):
        bits.append(s >> 5)
        s = int(back[t][s])
    return np.array(bits[: k - 1 : -1])


# ---- MIB, 36.212 5.3.1 and 36.331 ----

ANTENNA_MASK = {1: [0] * 16, 2: [1] * 16, 4: [0, 1] * 8}


def _mib_word(bits, mask=0):
    return conv(list(bits) + digits(crc(bits, 0x1021, 16) ^ mask, 16))


_SFN = np.array([_mib_word([0] * 6 + digits(s, 8) + [0] * 10) for s in range(256)])
_UNIT = np.array([_mib_word(np.eye(24, dtype=int)[j]) for j in [*range(6), *range(14, 24)]])


def mib_decode(soft, pci, antennas, rest=range(0, 6 << 13, 1024)):
    """soft[frames, 480] of consecutive frames. Compares them with every possible MIB, because the
    frame number changes and the sum over many frames has to follow it.
    rest: values of the other 16 bits to try. -> (sigma, first frame number, those 16 bits)"""
    n, rest = len(soft), np.asarray(rest)
    scramble = signs(pci, 1920).reshape(4, 480)
    words = np.zeros((len(rest), 120), "u1")
    for i in range(16):
        words ^= np.outer(rest >> (15 - i) & 1, _UNIT[i]).astype("u1")
    words ^= _mib_word([0] * 24, number(ANTENNA_MASK[antennas])).astype("u1")
    words = (1 - 2.0 * words).astype("f4")
    scale, best = np.sqrt((soft**2).sum()) + 1e-9, (0.0, 0, 0)
    for first in range(4):  # place of the first frame in 40 ms
        f = first + np.arange(n)
        d = (soft * scramble[f % 4]).reshape(n, 4, 120).sum(1)
        part = np.zeros((f[-1] // 4 + 1, 120))
        np.add.at(part, f // 4, d)
        i = np.arange(len(part))
        total = np.array(
            [(part * (1 - 2.0 * _SFN[(b + i) % 256])).sum(0) for b in range(256)], "f4"
        )
        for b in range(0, 256, 16):
            q = total[b : b + 16] @ words.T
            j, k = np.unravel_index(int(q.argmax()), q.shape)
            best = max(best, (float(q[j, k] / scale), int(4 * (b + j) + first), int(rest[k])))
    return best


def mib_fields(rest):
    """-> resource blocks, PHICH extended, PHICH groups Ng"""
    return WIDTHS[rest >> 13], bool(rest >> 12 & 1), (1 / 6, 1 / 2, 1, 2)[rest >> 10 & 3]


# ---- control messages, 36.212 5.3.3.1 ----


def riv_bits(n):
    return int(np.ceil(np.log2(n * (n + 1) / 2)))


def dci_sizes(blocks):
    """bits of the formats 1A and 1C (FDD)"""
    a = 15 + riv_bits(blocks)
    a += a in (12, 14, 16, 20, 24, 26, 32, 40, 44, 56)
    return a, 5 + riv_bits(_gap(blocks, 0)[1] // _step(blocks)) + (blocks >= 50)


def dci_decode(soft, n):
    """soft bits of one candidate -> n bits, RNTI"""
    k = n + 16
    d = np.zeros(3 * k)
    np.add.at(d, conv_order(k)[np.arange(len(soft)) % (3 * k)], soft)
    b = viterbi(d.reshape(3, k))
    return b[:n], number(b[n:]) ^ crc(b[:n], 0x1021, 16)


def rv_flip(blocks, rv, length):
    """signs that turn a message 1A with this redundancy version into the one with version 0"""
    n = dci_sizes(blocks)[0]
    b = np.zeros(n, int)
    at = 12 + riv_bits(blocks)
    b[at : at + 2] = digits(rv, 2)
    w = conv(list(b) + digits(crc(b, 0x1021, 16), 16))
    return 1 - 2.0 * w[np.arange(length) % len(w)]


# ---- which resource blocks, 36.213 7.1.6.3 and 36.211 6.2.3.2 ----


def _step(blocks):
    return 4 if blocks >= 50 else 2


def _gap(blocks, second):
    """gap, usable virtual blocks, size of an interleaver unit"""
    g = {6: (3,), 15: (8,), 25: (12,), 50: (27, 9), 75: (32, 16), 100: (48, 16)}[blocks][second]
    if second:
        return g, blocks // (2 * g) * 2 * g, 2 * g
    n = 2 * min(g, blocks - g)
    return g, n, n


def _riv(v, n):
    length, start = v // n + 1, v % n
    return (start, length) if length + start <= n else (n - 1 - start, n - length + 2)


def _spread(virtual, blocks, second):
    """distributed virtual blocks -> blocks of both slots"""
    gap, _, unit = _gap(blocks, second)
    p = 1 if blocks <= 10 else 2 if blocks <= 26 else 3 if blocks <= 63 else 4
    rows = -(-unit // (4 * p)) * p
    empty = 4 * rows - unit
    slots = [], []
    for v in virtual:
        q, n = divmod(int(v), unit)
        if empty and n >= unit - empty:
            a = 2 * rows * (n % 2) + n // 2 - rows + (0 if n % 2 else empty // 2)
        else:
            a = rows * (n % 4) + n // 4 - (empty // 2 if n % 4 >= 2 else 0)
        for s, x in zip(slots, (a, (a + unit // 2) % unit)):
            s.append(q * unit + x + (gap - unit // 2 if x >= unit // 2 else 0))
    return np.sort(np.array(slots), 1)


# Message sizes in bits: 36.213 table 7.1.7.2.1-1 for 2 and 3 blocks, table 7.1.7.2.3-1 for 1C
# fmt: off
SIZE_2 = (32, 56, 72, 104, 120, 144, 176, 224, 256, 296, 328, 376, 440, 488, 552, 600, 632, 696, 776,
          840, 904, 1000, 1064, 1128, 1192, 1256, 1480)
SIZE_3 = (56, 88, 144, 176, 208, 224, 256, 328, 392, 456, 504, 584, 680, 744, 840, 904, 968, 1064,
          1160, 1288, 1384, 1480, 1608, 1736, 1800, 1864, 2216)
SIZE_1C = (40, 56, 72, 120, 136, 144, 176, 208, 224, 256, 280, 296, 328, 336, 392, 488, 552, 600, 632,
           696, 776, 840, 904, 1000, 1064, 1128, 1224, 1288, 1384, 1480, 1608, 1736)
# fmt: on


def grant(bits, blocks):
    """-> blocks[2 slots, n], message size, redundancy version (None: by the frame number), or None"""
    b = [int(x) for x in bits]
    if len(b) == dci_sizes(blocks)[1]:  # 1C
        second = b.pop(0) if blocks >= 50 else 0
        step, usable = _step(blocks), _gap(blocks, second)[1]
        start, n = _riv(number(b[:-5]), _gap(blocks, 0)[1] // step)
        if (start + n) * step > usable:
            return None
        v = np.arange(start * step, (start + n) * step)
        return _spread(v, blocks, second), SIZE_1C[number(b[-5:])], None
    r = 2 + riv_bits(blocks)
    start, n = _riv(number(b[2:r]), blocks)
    mcs, second, rv, three = number(b[r : r + 5]), b[r + 8], number(b[r + 9 : r + 11]), b[r + 12]
    if not b[0] or mcs > 26 or start + n > blocks:
        return None
    v = np.arange(start, start + n)
    if b[1]:
        second = second if blocks >= 50 else 0
        if start + n > _gap(blocks, second)[1]:
            return None
        v = _spread(v, blocks, second)
    else:
        v = np.array([v, v])
    return v, (SIZE_3 if three else SIZE_2)[mcs], rv


# ---- turbo code, 36.212 5.1.3.2 and 5.1.4.1 ----

# f1, f2 of the interleaver for k = 40, 48 ... 512, 528 ... 1024, 1056 ... 2048, 2112 ... 2240
QPP = {}
_k = [*range(40, 512, 8), *range(512, 1024, 16), *range(1024, 2048, 32), *range(2048, 2241, 64)]
_f = """
3,10 7,12 19,42 7,16 7,18 11,20 5,22 11,24 7,26 41,84 103,90 15,32 9,34 17,108 9,38 21,120 101,84
21,44 57,46 23,48 13,50 27,52 11,36 27,56 85,58 29,60 33,62 15,32 17,198 33,68 103,210 19,36 19,74
37,76 19,78 21,120 21,82 115,84 193,86 21,44 133,90 81,46 45,94 23,48 243,98 151,40 155,102 25,52
51,106 47,72 91,110 29,168 29,114 247,58 29,118 89,180 91,122 157,62 55,84 31,64 17,66 35,68
227,420 65,96 19,74 37,76 41,234 39,80 185,82 43,252 21,86 155,44 79,120 139,92 23,94 217,48 25,98
17,80 127,102 25,52 239,106 17,48 137,110 215,112 29,114 15,58 147,118 29,60 59,122 65,124 55,84
31,64 17,66 171,204 67,140 35,72 19,74 39,76 19,78 199,240 21,82 211,252 21,86 43,88 149,60 45,92
49,846 71,48 13,28 17,80 25,102 183,104 55,954 127,96 27,110 29,112 29,114 57,116 45,354 31,120
59,610 185,124 113,420 31,64 17,66 171,136 209,420
"""
for _a, _b in zip(_k, _f.split()):
    QPP[_a] = tuple(map(int, _b.split(",")))

_NEXT, _PARITY = np.zeros((8, 2), int), np.zeros((8, 2), int)
for _s in range(8):
    for _u in (0, 1):
        _x = _u ^ (_s >> 1 & 1) ^ (_s & 1)
        _NEXT[_s, _u] = _x << 2 | _s >> 1
        _PARITY[_s, _u] = _x ^ (_s >> 2) ^ (_s & 1)
_S, _U = np.repeat(np.arange(8), 2), np.tile([0, 1], 8)
_N, _P = _NEXT[_S, _U], _PARITY[_S, _U]
_BY_NEXT, _PAIRS = np.argsort(_N, kind="stable"), np.arange(0, 16, 2)


def _half(bits, parity, tail_bits, tail_parity):
    """one of the two decoders (log-MAP) -> soft bits"""
    k = len(bits)
    branch = 0.5 * (np.outer(bits, 1 - 2 * _U) + np.outer(parity, 1 - 2 * _P))
    a = np.full((k + 1, 8), -1e9)
    a[0, 0] = 0
    for i in range(k):
        a[i + 1] = np.logaddexp.reduceat((a[i, _S] + branch[i])[_BY_NEXT], _PAIRS)
        a[i + 1] -= a[i + 1].max()
    b = np.full(8, -1e9)
    b[0] = 0
    ends = _U == (_S >> 1 & 1) ^ (_S & 1)
    for i in (2, 1, 0):
        t = 0.5 * (tail_bits[i] * (1 - 2 * _U) + tail_parity[i] * (1 - 2 * _P)) + b[_N]
        b = np.logaddexp.reduceat(np.where(ends, t, -1e9), _PAIRS)
    out, zero = np.empty(k), _U == 0
    for i in range(k - 1, -1, -1):
        t = branch[i] + b[_N]
        q = a[i, _S] + t
        out[i] = np.logaddexp.reduce(q[zero]) - np.logaddexp.reduce(q[~zero])
        b = np.logaddexp.reduceat(t, _PAIRS)
        b -= b.max()
    return out


def _turbo(d, fill, rounds=8):
    k = d.shape[1] - 4
    f1, f2 = QPP[k]
    order = np.array([(f1 * i + f2 * i * i) % k for i in range(k)])
    x, p1, p2, t = d[0, :k].copy(), d[1, :k].copy(), d[2, :k], d[:, k:].T.ravel()
    x[:fill] = p1[:fill] = 60  # known zeros
    extra = np.zeros(k)
    for _ in range(rounds):
        e1 = _half(x + extra, p1, t[0:6:2], t[1:6:2]) - x - extra
        y = (x + e1)[order]
        b = _half(y, p2, t[6::2], t[7::2])
        extra[order] = b - y
        bits = np.empty(k, int)
        bits[order] = b < 0
        bits = bits[fill:]
        if bits.any() and crc(bits, 0x864CFB, 24) == 0:
            return bits[:-24]
    return None


def _buffer(k, fill):
    """what stands at each place of the circular buffer: index in d[3, k + 4], -1 = nothing"""
    n, rows = k + 4, -(-(k + 4) // 32)
    size = 32 * rows
    perm = np.array([int(f"{i:05b}"[::-1], 2) for i in range(32)])
    y = np.concatenate([np.full(size - n, -1), np.arange(n)])
    a = y.reshape(rows, 32)[:, perm].T.ravel()
    i = np.arange(size)
    c = y[(perm[i // rows] + 32 * (i % rows) + 1) % size]
    w = np.empty(3 * size, int)
    w[:size] = np.where(a >= fill, a, -1)
    w[size::2] = np.where(a >= fill, a + n, -1)
    w[size + 1 :: 2] = np.where(c >= 0, c + 2 * n, -1)
    return w, rows


def message_decode(parts, size):
    """parts: [(redundancy version, soft bits)] of the same message -> bits, None if the CRC fails"""
    k = min(k for k in QPP if k >= size + 24)
    fill = k - size - 24
    w, rows = _buffer(k, fill)
    d = np.zeros(3 * (k + 4))
    for rv, soft in parts:
        s = np.roll(w, -rows * (2 * -(-len(w) // (8 * rows)) * rv + 2))
        s = s[s >= 0]
        np.add.at(d, s[np.arange(len(soft)) % len(s)], soft)
    return _turbo(np.clip(d, -50, 50).reshape(3, k + 4), fill)


# ---- SIB1, 36.331 6.2.2 ----


def sib1_fields(bits):
    """the start of SystemInformationBlockType1, None if it is another message"""
    at = 0

    def take(n):
        nonlocal at
        at += n
        return number(bits[at - n : at])

    if take(2) != 1:
        return None
    take(3)
    closed_group = take(1)
    networks, mcc = [], "?"
    for _ in range(take(3) + 1):
        if take(1):
            mcc = "".join(str(take(4)) for _ in range(3))
        mnc = [take(4) for _ in range(2 + take(1))]
        networks.append(mcc + "-" + "".join(map(str, mnc)))
        take(1)
    area, cell = take(16), take(28)
    barred = take(1) == 0
    take(2 + 27 * closed_group)
    offset, level = take(1), 2 * (take(6) - 70)
    take(3 * offset)
    if number(bits[2:3]):  # p-Max
        take(6)
    return dict(
        networks=networks, area=area, cell=cell, barred=barred, level=level, band=take(6) + 1
    )
