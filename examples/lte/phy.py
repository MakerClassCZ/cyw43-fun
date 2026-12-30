"""From samples (1 MS/s) of a piece of an LTE channel to soft bits: time, frequency, cell number, channel.
Section numbers: 3GPP TS 36.211. Frequencies in MHz, times in us. FDD, normal cyclic prefix."""

from functools import lru_cache

import numpy as np

import coding

SYMBOL = np.array(
    [s * 500 + 5.2083 + i * 71.3542 for s in (0, 1) for i in range(7)]
)  # in a subframe
LONG = np.arange(67)  # samples of a symbol
HALF = 0.497  # usable to each side of the tuned frequency
LEVEL = np.array([1.0, 3.3, -1.0, -3.3], "f4")  # 2 bits: sign, larger than one sigma


def unpack(data):
    """bytes of the sdr example in its wide mode -> complex samples"""
    d = np.frombuffer(data, "u1")
    v = np.empty(2 * len(d), "u1")
    v[::2], v[1::2] = d >> 4, d & 15
    return LEVEL[v >> 2] + 1j * LEVEL[v & 3]


def tones(blocks):
    """offsets of the subcarriers from the middle of the channel, which has none"""
    k = np.arange(12 * blocks) - 6 * blocks
    return np.where(k < 0, k, k + 1) * 15e-3


# ---- synchronisation signals, 6.11 ----


def pss(nid2):
    k = np.arange(62)
    u = (25, 29, 34)[nid2]
    return np.exp(-1j * np.pi * u * np.where(k < 31, k * (k + 1), (k + 1) * (k + 2)) / 63)


def _m(taps):
    x = [0, 0, 0, 0, 1]
    for i in range(26):
        x.append(sum(x[i + t] for t in taps) % 2)
    return 1 - 2 * np.array(x)


def _sss():
    """[nid2][168 * 2, 62]: all signals of the subframes 0 and 5"""
    s, c, z = _m((0, 2)), _m((0, 3)), _m((0, 1, 2, 4))
    n, out = np.arange(31), np.empty((3, 168, 2, 62))
    for nid1 in range(168):
        q = nid1 // 30
        q = (nid1 + q * (q + 1) // 2) // 30
        m = nid1 + q * (q + 1) // 2
        m0 = m % 31
        m1 = (m0 + m // 31 + 1) % 31
        for nid2 in range(3):
            for half, (a, b) in enumerate(((m0, m1), (m1, m0))):
                d = out[nid2, nid1, half]
                d[::2] = s[(n + a) % 31] * c[(n + nid2) % 31]
                d[1::2] = s[(n + b) % 31] * c[(n + nid2 + 3) % 31] * z[(n + a % 8) % 31]
    return out


MIDDLE = tones(6)[5:67]  # the 62 subcarriers of both signals
_SIZE = 2048
_STEP = _SIZE - 64  # the last places of a piece do not hold the whole signal


def _pieces(z):
    """spectra of overlapping pieces, levelled, without steady lines"""
    x = np.lib.stride_tricks.sliding_window_view(z, _SIZE)[::_STEP]
    x = np.fft.fft(x, axis=1).astype("c8")
    p = np.median(abs(x) ** 2, 0)
    level = np.repeat([np.median(q) for q in p.reshape(64, -1)], _SIZE // 64) + 1e-9
    x /= np.sqrt(level).astype("f4")
    x[:, p > 5 * level] = 0
    return x


def _fold(x, wave, f, ppms):
    """power of the signal at the frequency f, all with the same time modulo 5 ms added up.
    The time drifts too: best (sigma, ppm, time) of these"""
    k = round(f * _SIZE)
    h = np.roll(np.conj(wave), k)
    h[abs(np.fft.fftfreq(_SIZE) - k / _SIZE) > 0.5] = 0  # nothing beyond the edge
    y = np.empty((len(x), _STEP), "f4")
    for i in range(0, len(x), 16):  # stays in the cache
        c = np.fft.ifft(x[i : i + 16] * h, axis=1)[:, :_STEP]
        y[i : i + 16] = c.real**2 + c.imag**2
    y = y.ravel()
    n = max(1, len(y) // 40000)  # 40 ms: 20 ppm move it by less than 1 us
    y = y[: n * 40000].reshape(n, -1, 5000).sum(1)
    m, best = y.mean() * n, (0.0,)
    for ppm in ppms:
        total = sum(np.roll(y[i], -round(i * 40000 * ppm * 1e-6)) for i in range(n))
        k = int(total.argmax())
        # the power of noise is exponential, 8 values are added in 40 ms
        best = max(best, (float((total[k] - m) / m * np.sqrt(8 * n)), float(ppm), k))
    return best


@lru_cache
def _pss_spectrum(nid2):
    w = np.exp(2j * np.pi * np.outer(LONG, MIDDLE)) @ pss(nid2)
    return np.fft.fft(w, _SIZE).astype("c8")


def find_pss(z, lo, channels, ppms):
    """best (sigma, channel in MHz, nid2, ppm, time modulo 5 ms) of each channel"""
    x = _pieces(z)
    step = (ppms[1] - ppms[0]) / 4
    out = []
    for mhz in channels:
        best = (0.0,)
        for ppm in ppms:
            f = mhz * (1 - ppm * 1e-6) - lo
            if abs(f) > 0.55:
                continue
            for nid2 in range(3):
                sigma, fine, t = _fold(x, _pss_spectrum(nid2), f, ppm + step * np.arange(-2, 3))
                best = max(best, (sigma, mhz, nid2, fine, t))
        if best[0]:
            out.append(best)
    return out


def find_sss(z, lo, mhz, nid2, ppm, time):
    """the cell number: (sigma, PCI, start of a frame, sigma of the second best number)"""
    f = (mhz + MIDDLE) * (1 - ppm * 1e-6) - lo
    seen = abs(f) < HALF
    n = np.arange(1, len(z) // 5000 - 1)
    t = (time + 5000 * n - 71.354) * (1 + ppm * 1e-6)
    i = np.floor(t).astype(int)
    y = z[i[:, None] + LONG] @ np.exp(-2j * np.pi * np.outer(LONG, f))
    y = y * np.exp(2j * np.pi * np.outer(t - i, MIDDLE)) * seen
    y /= np.sqrt((abs(y) ** 2).sum(1, keepdims=True)) + 1e-9
    p = abs(np.einsum("nk,ihk->nih", y, _sss_table()[nid2])) ** 2  # noise: exponential, mean 1
    even, odd = p[n % 2 == 0].sum(0), p[n % 2 == 1].sum(0)
    q = np.stack([even[:, 0] + odd[:, 1], even[:, 1] + odd[:, 0]], 1)
    q = (q - len(n)) / np.sqrt(len(n))
    nid1, half = np.unravel_index(int(q.argmax()), q.shape)
    second = np.delete(q, nid1, 0).max()
    start = time - SYMBOL[6] + 5000 * int(half)
    return float(q[nid1, half]), int(3 * nid1 + nid2), float(start % 10000), float(second)


@lru_cache
def _sss_table():
    return _sss()


# ---- pilots (cell-specific reference signals), 6.10.1 ----


@lru_cache(maxsize=2000)
def pilot(pci, blocks, subframe, symbol, port):
    """subcarriers and values, None if this antenna has none in the symbol"""
    slot, i = 2 * subframe + symbol // 7, symbol % 7
    if port < 2:
        if i not in (0, 4):
            return None
        v = 3 * ((i == 4) ^ (port == 1))
    else:
        if i != 1:
            return None
        v = 3 * (slot % 2) + 3 * (port == 3)
    c = coding.signs(1024 * (7 * (slot + 1) + i + 1) * (2 * pci + 1) + 2 * pci + 1, 440)
    m = np.arange(110 - blocks, 110 + blocks)
    k = np.arange(2 * blocks) * 6 + (v + pci) % 6
    return k, (c[2 * m] + 1j * c[2 * m + 1]) / 2**0.5


def visible(lo, mhz, blocks, ppm):
    f = (mhz + tones(blocks)) * (1 - ppm * 1e-6) - lo
    return np.nonzero(abs(f) < HALF)[0]


FRAME = 10000


def find_frames(z, lo, mhz, blocks, pci, seen, time, window, ppms):
    """start of a frame near a time, from the pilots: up to 8 of (sigma, time, ppm), the best first"""
    n = min(len(z) // FRAME - 2, 600)
    wave = []
    all_tones = tones(blocks)
    for port in (0, 1):
        for half in (0, 1):  # the channel changes within 10 ms
            w = np.zeros(FRAME, complex)
            for sf in range(5 * half, 5 * half + 5):
                for q in range(14):
                    p = pilot(pci, blocks, sf, q, port)
                    if p is None:
                        continue
                    on = np.isin(p[0], seen)
                    at = sf * 1000 + SYMBOL[q]
                    i = round(at) + LONG[:-1]
                    v = np.exp(2j * np.pi * np.outer(i - at, all_tones[p[0][on]])) @ p[1][on]
                    w[i % FRAME] += v * np.exp(2j * np.pi * (mhz - lo) * i)
            wave.append(np.conj(np.fft.fft(w)))
    d = (np.arange(FRAME) - time + FRAME / 2) % FRAME - FRAME / 2
    out = []
    for ppm in ppms:
        start = np.round(np.arange(n) * FRAME * (1 + ppm * 1e-6)).astype(int)
        turn = np.exp(2j * np.pi * mhz * ppm * 1e-6 * np.arange(FRAME))
        x = np.fft.fft(z[start[:, None] + np.arange(FRAME)] * turn, axis=1).astype("c8")
        for j in (-1, 0, 1):  # steps of 100 Hz
            p = sum(
                (abs(np.fft.ifft(x * np.roll(w, j).astype("c8"), axis=1)) ** 2).sum(0) for w in wave
            )
            middle, sigma = np.median(p), p.std()
            p = np.where(abs(d) <= window, p, middle)
            p -= sigma * abs(d) / 2500  # far from the expected time it has to be stronger
            for _ in range(8):
                i = int(p.argmax())
                out.append((float((p[i] - middle) / sigma), i, float(ppm - j * 1e-4 / mhz * 1e6)))
                p[np.arange(i - 30, i + 31) % FRAME] = 0
    best = []
    for c in sorted(out, reverse=True):
        if all(abs(c[1] - b[1]) > 20 for b in best):
            best.append(c)
    return best[:1] if len(best) > 1 and best[0][0] > 2 * best[1][0] else best[:8]


class Piece:
    """The visible subcarriers of a record: y[subframe, symbol, tone] and the channel from the pilots"""

    def __init__(self, z, lo, mhz, blocks, pci, seen, time, ppm):
        self.pci, self.blocks, self.seen, self.time, self.ppm = pci, blocks, seen, time, ppm
        self.f = tones(blocks)[seen]
        n = int((len(z) - time) / 1000 - 1) // 10 * 10
        carrier = mhz * (1 - ppm * 1e-6) - lo
        down = np.exp(-2j * np.pi * np.outer(LONG, (mhz + self.f) * (1 - ppm * 1e-6) - lo))
        self.y = np.empty((n, 14, len(seen)), "c8")
        for q in range(14):
            t = (time + 1000.0 * np.arange(n) + SYMBOL[q]) * (1 + ppm * 1e-6)
            i = np.floor(t).astype(int)
            turn = np.exp(2j * np.pi * (np.outer(t - i, self.f) - carrier * i[:, None]))
            self.y[:, q] = (z[i[:, None] + LONG] @ down) * turn
        self.y /= np.sqrt((abs(self.y) ** 2).mean())
        self._pilots()

    def _pilots(self):
        """what is left of frequency and delay, from the peak of the pilots' spectrum"""
        self.ports, best = [], (0.0, 0.0, 0.0)
        g = self.f - self.f.mean()
        for port in range(4):
            t, a, f = [], [], []
            for q in range(14):
                for sf in range(10):
                    p = pilot(self.pci, self.blocks, sf, q, port)
                    if p is None:
                        break
                    on = np.nonzero(np.isin(p[0], self.seen))[0]
                    k = np.searchsorted(self.seen, p[0][on])
                    n = np.arange(sf, len(self.y), 10)
                    r = np.zeros((2, len(n), 12), complex)
                    r[0, :, : len(on)] = self.y[n, q][:, k] * np.conj(p[1][on])
                    r[1, :, : len(on)] = g[k]
                    t.append(n * 1000.0 + SYMBOL[q])
                    a.append(r[0])
                    f.append(r[1].real)
            t, a, f = (np.concatenate(v) for v in (t, a, f))
            o = np.argsort(t)
            self.ports.append((t[o], a[o], f[o]))
            for delay in np.arange(-3, 3.1, 0.5):
                best = max(best, (*self._peak(*self.ports[-1], delay), float(delay)))
        self.peak, self.rest, self.delay = best  # noise gives a peak of about 30

    @staticmethod
    def _peak(t, a, f, delay):
        s = (a * np.exp(2j * np.pi * f * delay)).sum(1)
        n = 7000  # half a second in steps of 1/14 ms
        i = np.round(t / 1000 * 14).astype(int)
        m = max(1, i.max() // n)
        x = np.zeros((m + 1) * n, complex)
        np.add.at(x, i, s)
        p = (abs(np.fft.fft(x.reshape(-1, n)[:m], 2 * n, axis=1)) ** 2).sum(0)
        hz = np.fft.fftfreq(2 * n, 1 / 14e3)
        k = int(np.where(abs(hz) < 300, p, 0).argmax())
        return float(p[k] / (abs(s) ** 2).mean() / len(s) * (m + 1)), float(hz[k])

    def true_ppm(self, mhz):
        return self.ppm - self.rest / mhz

    def channel(self, t, smooth=10.0):
        """[port, time, tone] at the times t, pilots averaged over about 10 ms"""
        out = np.empty((4, len(t), len(self.f)), complex)
        slope = np.exp(-2j * np.pi * (self.f - self.f.mean()) * self.delay)
        for port, (tp, a, f) in enumerate(self.ports):
            s = (a * np.exp(2j * np.pi * f * self.delay)).sum(1)
            s *= np.exp(-2e-6j * np.pi * self.rest * tp)
            i = np.round(tp / 250).astype(int)
            n = i.max() + 2
            v, w = np.zeros(n, complex), np.zeros(n)
            np.add.at(v, i, s)
            np.add.at(w, i, (a != 0).sum(1))
            d = np.minimum(np.arange(2 * n), 2 * n - np.arange(2 * n)) * 0.25
            kernel = np.fft.fft(np.exp(-0.5 * (d / smooth) ** 2))
            v, w = (np.fft.ifft(np.fft.fft(x, 2 * n) * kernel)[:n] for x in (v, w))
            v /= w.real + 1e-9
            h = np.interp(t / 250, np.arange(n), v.real) + 1j * np.interp(
                t / 250, np.arange(n), v.imag
            )
            out[port] = np.outer(h * np.exp(2e-6j * np.pi * self.rest * t), slope)
        return out

    def symbols(self, subframe, q, antennas, control=False):
        """soft symbols of all frames and the power of the channel: [frame, tone] each"""
        n = np.arange(len(self.y) // 10) * 10 + subframe
        h = self.channel(n * 1000.0 + SYMBOL[q])
        k = data_tones(self.pci, self.blocks, q, antennas, control)
        return combine(self.y[n, q], h, k, self.seen, antennas)


def data_tones(pci, blocks, q, antennas, control=False):
    """subcarriers without pilots, in the order of the data"""
    k, i = np.arange(12 * blocks), q % 7
    if i in (0, 4):
        if antennas == 1 and not control:
            return k[k % 6 != (pci + 3 * (i == 4)) % 6]
        return k[k % 3 != pci % 3]
    return k[k % 3 != pci % 3] if i == 1 and antennas == 4 else k


def combine(y, h, k, seen, antennas):
    """transmit diversity, 6.3.4.3: y[time, seen], h[port, time, seen] -> soft symbols, weight"""
    x, w = np.zeros(y.shape, complex), np.zeros(y.shape)
    if antennas == 1:
        i = np.searchsorted(seen, k[np.isin(k, seen)])
        x[:, i], w[:, i] = np.conj(h[0][:, i]) * y[:, i], abs(h[0][:, i]) ** 2
        return x, w
    k = k.reshape(-1, 2)
    turn = np.arange(len(k)) % 2 if antennas == 4 else np.zeros(len(k), int)
    whole = np.isin(k, seen).all(1)
    k, turn = np.searchsorted(seen, k[whole]), turn[whole]
    for g in (0, 1):
        i, j = k[turn == g].T
        p, r = (h[g], h[g + 2]) if antennas == 4 else (h[0], h[1])
        x[:, i] = np.conj(p[:, i]) * y[:, i] + r[:, j] * np.conj(y[:, j])
        x[:, j] = np.conj(p[:, j]) * y[:, j] - r[:, i] * np.conj(y[:, i])
        w[:, i] = abs(p[:, i]) ** 2 + abs(r[:, j]) ** 2
        w[:, j] = abs(p[:, j]) ** 2 + abs(r[:, i]) ** 2
    return x, w


def soft_bits(x):
    """QPSK symbols -> bits, along the last axis"""
    return np.stack([x.real, x.imag], -1).reshape(*x.shape[:-1], -1)


# ---- broadcast channel, 6.6 ----


def mib_bits(piece, antennas):
    """soft bits [frame, 480] of a piece with the middle of the channel (blocks = 6)"""
    out = []
    n = np.arange(len(piece.y) // 10) * 10
    for q in range(7, 11):
        h = piece.channel(n * 1000.0 + SYMBOL[q])
        k = np.arange(72)
        if q < 9:  # leaves the pilots of 4 antennas out, whatever the cell has
            k = k[k % 3 != piece.pci % 3]
        x = np.zeros((len(n), 72), complex)
        x[:, piece.seen] = combine(piece.y[n, q], h, k, piece.seen, antennas)[0]
        out.append(x[:, k])
    return soft_bits(np.concatenate(out, 1))


# ---- control channel, 6.7 to 6.9 ----


def _groups(pci, blocks, q, antennas):
    """groups of 4 subcarriers in a symbol of the control region: (first, the four)"""
    k = np.arange(12 * blocks)
    if q == 0 or q == 1 and antennas == 4:
        return [(i, k[i : i + 6][k[i : i + 6] % 3 != pci % 3]) for i in range(0, 12 * blocks, 6)]
    return [(i, k[i : i + 4]) for i in range(0, 12 * blocks, 4)]


def control_bits(x, pci, blocks, antennas, symbols, phich, subframe=5):
    """x[symbol, tone] -> soft bits of the control channel in elements of 72 bits"""
    long, ng = phich
    groups = [_groups(pci, blocks, q, antennas) for q in range(symbols)]
    first = 6 * (pci % (2 * blocks))
    used = [{(first + i * blocks // 2 * 6) % (12 * blocks) for i in range(4)}] + [set()] * 3
    free = [[g[0] for g in groups[q] if g[0] not in used[q]] for q in range(symbols)]
    taken = [set(u) for u in used]
    for i in range(3):
        q = i if long else 0
        n = len(free[q])
        for m in range(int(np.ceil(ng * blocks / 8 - 1e-9))):
            taken[q].add(free[q][(pci * n // len(free[0]) + m + i * n // 3) % n])
    order = sorted(
        (g[0], q, tuple(g[1])) for q in range(symbols) for g in groups[q] if g[0] not in taken[q]
    )
    y = np.array([x[q, list(k)] for _, q, k in order])
    n = len(y)
    z = np.empty_like(y)
    z[coding.interleave(n)] = np.roll(y, pci, 0)
    b = soft_bits(z.ravel())
    b *= coding.signs(subframe * 512 + pci, len(b))
    return b[: n // 9 * 72]


# ---- shared channel, 6.3 and 6.4 ----


def shared_bits(x, pci, blocks, antennas, where, symbols, subframe=5):
    """x[symbol, tone] -> soft bits of a message to all, sent on the blocks where[slot]"""
    out = []
    for q in range(symbols, 14):
        k = data_tones(pci, blocks, q, antennas)
        k = k[np.isin(k // 12, where[q // 7])]
        if subframe in (0, 5) and q in (5, 6):  # synchronisation signals
            k = k[abs(k - 6 * blocks + 0.5) > 36]
        out.append(x[q, k])
    b = soft_bits(np.concatenate(out))
    return b * coding.signs(coding.SI_RNTI * 16384 + subframe * 512 + pci, len(b))
