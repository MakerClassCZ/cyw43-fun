"""Finds LTE cells of band 7 and reads who runs them. The board runs examples/sdr.
python lte.py PORT          searches 2620 to 2690 MHz
python lte.py PORT 2670     reads the channel with this middle frequency"""

import argparse, json, os, sys, time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

for _v in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS"):  # the pieces are worked on in parallel
    os.environ.setdefault(_v, "1")
import numpy as np

import coding, phy

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "sdr"))

SEARCH, CHECK = 2.0, 4.0  # s
CRYSTAL = 20  # ppm it may be off
RV = 0, 2, 3, 1  # redundancy versions of the four frames in 80 ms, 36.321 5.3.1
BYTES = 500000  # a second, two samples in a byte
STEADY = 60  # peak of the pilots, noise gives about 30


class Board:
    def __init__(self, port, save=None):
        from rtl_tcp import Radio

        self.radio, self.save, self.n = Radio(port), save, 0
        self.radio.send("S")
        self.radio.send("G 7")
        if save:
            save.mkdir(parents=True, exist_ok=True)

    def record(self, mhz, seconds):
        """-> packed samples, time of the end by the clock of the PC"""
        r = self.radio
        for _ in range(3):
            r.text = ""
            r.send("W %d" % (mhz * 1000000))
            end = time.time() + 0.1
            while time.time() < end or not r.queue.empty():  # from before the tuning
                r.block(0.02)
            if r.text:
                sys.exit("\n" + r.text + ". Does the board run examples/sdr of this version?")
            for _ in range(8):
                r.block()
            r.gaps, lost, d = 0, r.lost, bytearray()
            while len(d) < seconds * BYTES:
                b = r.block()
                if b is None:
                    sys.exit("\nno samples from the board")
                d += b
            end = time.time()
            if not r.gaps and r.lost == lost:
                break
        else:
            sys.exit("\nsamples were lost at %d MHz: use another USB port" % mhz)
        if self.save:
            name = "%03d_%d.bin" % (self.n, mhz)
            (self.save / name).write_bytes(d)
            with open(self.save / "index.jsonl", "a") as f:
                f.write(json.dumps(dict(file=name, mhz=mhz, end=end)) + "\n")
            self.n += 1
        return bytes(d), end

    def close(self):
        self.radio.send("S")


class Folder:
    """records made with --save, in the same order"""

    def __init__(self, path):
        self.path = path
        self.left = [json.loads(line) for line in open(path / "index.jsonl")]

    def record(self, mhz, seconds):
        for i, r in enumerate(self.left):
            if r["mhz"] == mhz:
                del self.left[i]
                return (self.path / r["file"]).read_bytes(), r["end"]
        raise LookupError("no more records of %d MHz" % mhz)

    def close(self):
        pass


# ---- search ----


def search_piece(data, lo, ppms):
    """[(sigma of the secondary signal, PCI, result of find_pss)] for each channel around lo"""
    z = phy.unpack(data)
    found = phy.find_pss(z, lo, [round(lo + k / 10, 1) for k in range(-4, 6)], ppms)
    return [(*phy.find_sss(z, lo, *c[1:])[:2], c) for c in found]


def check_cell(data, lo, found, expected=None):
    """another record: fine frequency and the cell number, which has to be the same again"""
    z = phy.unpack(data)
    _, mhz, nid2, ppm, _ = found
    near = phy.find_pss(z, lo, [mhz], np.arange(ppm - 2.5, ppm + 2.6, 0.5))[0]
    if near[2] != nid2:
        return None
    sigma, pci, start, second = phy.find_sss(z, lo, mhz, nid2, near[3], near[4])
    if near[0] < 5.5 or sigma < 6 or sigma < 1.5 * second or expected not in (None, pci):
        return None
    return dict(mhz=mhz, pci=pci, ppm=near[3], start=start, sigma=near[0], sss=sigma)


def middle(mhz):
    return int(np.floor(mhz + 0.45))


def search(source, pool, low, high):
    ppms = np.arange(-CRYSTAL, CRYSTAL + 1, 2.5)
    jobs = []
    for lo in range(low, high + 1):
        jobs.append(pool.submit(search_piece, source.record(lo, SEARCH)[0], lo, ppms))
        print("\rsearching, %d MHz " % lo, end="", flush=True)
    found = sorted((c for j in jobs for c in j.result()), reverse=True)
    best = []
    for _, pci, c in found:  # one channel shows up at its neighbours too
        if all(abs(c[1] - b[1]) > 0.25 for b, _ in best):
            best.append((c, pci))
    print("\rchecking the best 8 places")
    jobs = [
        pool.submit(check_cell, source.record(middle(c[1]), CHECK)[0], middle(c[1]), c, pci)
        for c, pci in best[:8]
    ]
    return [c for c in (j.result() for j in jobs) if c]


# ---- one cell ----


def read_middle(data, lo, cell, rest):
    """frame number and what the MIB says, from a record of the middle of the channel"""
    z = phy.unpack(data)
    mhz, pci = cell["mhz"], cell["pci"]
    ppm = cell["ppm"]
    channel = phy.find_pss(z, lo, [mhz], np.arange(ppm - 1.5, ppm + 1.6, 0.5))
    if not channel:
        return None
    _, _, _, ppm, t = channel[0]
    _, number, start, _ = phy.find_sss(z, lo, mhz, pci % 3, ppm, t)
    if number != pci:
        return None
    seen = phy.visible(lo, mhz, 6, ppm)
    frames = phy.find_frames(z, lo, mhz, 6, pci, seen, start, 5, [ppm - 0.25, ppm, ppm + 0.25])
    piece = phy.Piece(z, lo, mhz, 6, pci, seen, frames[0][1] + phy.FRAME, frames[0][2])
    best = (0.0,)
    for antennas in (1, 2, 4):
        bits = phy.mib_bits(piece, antennas)
        best = max(best, (*coding.mib_decode(bits, pci, antennas, rest), antennas))
    if best[0] < 9:  # newer cells use the spare bits
        for antennas in (1, 2, 4):
            bits = phy.mib_bits(piece, antennas)
            best = max(best, (*coding.mib_decode(bits, pci, antennas, range(6 << 13)), antennas))
    if best[0] < 8:
        return None
    sigma, frame, rest, antennas = best
    return dict(
        time=len(z) - piece.time,  # before the end of the record, us
        ppm=piece.true_ppm(mhz),
        sigma=sigma,
        frame=frame,
        rest=rest,
        antennas=antennas,
    )


def read_piece(data, lo, cell, guess, ppm):
    """soft symbols of subframe 5 of one piece: [frame, symbol, tone]"""
    z = phy.unpack(data)
    mhz, blocks, pci = cell["mhz"], cell["blocks"], cell["pci"]
    seen = phy.visible(lo, mhz, blocks, ppm)
    best = None
    for _, t, p in phy.find_frames(z, lo, mhz, blocks, pci, seen, guess, 4000, [ppm]):
        piece = phy.Piece(z, lo, mhz, blocks, pci, seen, t + phy.FRAME, p)
        if best is None or piece.peak > best.peak:
            best = piece
    if best.peak < STEADY:
        return None
    x = np.stack([best.symbols(5, q, cell["antennas"], q == 0)[0] for q in range(14)], 1)
    return len(z) - best.time, seen, x


def read_sib1(total, cell):
    """total[place in 80 ms, symbol, tone] -> bits of SIB1 or None, its blocks if they are known"""
    pci, blocks, antennas, phich = (cell[k] for k in ("pci", "blocks", "antennas", "phich"))
    x = 2.83 * total
    where = None
    more = blocks <= 10  # the control region is a symbol longer there
    for symbols in range(1 + more, 4 + more):
        if phich[0] and symbols < 3:
            continue
        control = [phy.control_bits(v, pci, blocks, antennas, symbols, phich) for v in x]
        grants = {}
        for places in ((0, 1, 2, 3), (0,), (1,), (2,), (3,)):
            for size in (4, 8):
                for at in range(0, min(16, len(control[0]) // 72) - size + 1, size):
                    part = [control[j][72 * at : 72 * (at + size)] for j in places]
                    for n in coding.dci_sizes(blocks):
                        soft = sum(
                            p * coding.rv_flip(blocks, RV[j], len(p))
                            if n > 15 and len(places) > 1
                            else p
                            for j, p in zip(places, part)
                        )
                        bits, rnti = coding.dci_decode(soft, n)
                        g = coding.grant(bits, blocks) if rnti == coding.SI_RNTI else None
                        if g:
                            for j in places:
                                grants[j] = g
        for size in {g[1] for g in grants.values()}:
            parts = [
                (RV[j], phy.shared_bits(x[j], pci, blocks, antennas, g[0], symbols))
                for j, g in grants.items()
                if g[1] == size
            ]
            bits = coding.message_decode(parts, size)
            if bits is not None:
                return bits, None
            where = np.unique(np.concatenate([g[0] for g in grants.values()]))
    return None, where


class Clock:
    """Frame time and crystal error from records of the middle of the channel. The crystal drifts with
    the temperature and the PC knows the time of a record only to about 1 ms."""

    def __init__(self, first):
        self.zero, self.frame, self.marks = None, None, []
        self.add(*first)

    def add(self, end, m):
        t = end - m["time"] * 1e-6
        if self.zero is None:
            self.zero, self.frame = t, m["frame"]
        t = (t - self.zero) * 100
        self.marks.append((end, m["ppm"], (t - round(t)) * 1e4))
        self.marks.sort()

    def at(self, end):
        """-> ppm, how much later than on the clock of the PC the frames start, us"""
        ends, ppms, late = zip(*self.marks)
        return float(np.interp(end, ends, ppms)), np.interp(end, ends, np.unwrap(late, period=1e4))

    def guess(self, end, samples):
        """place of the start of a frame in a record"""
        return (self.at(end)[1] - ((end - self.zero) * 1e6 - samples)) % 1e4

    def number(self, end, before):
        """number of the frame that starts so many us before the end"""
        return round(((end - self.zero) * 1e6 - before - self.at(end)[1]) / 1e4) + self.frame


def read_cell(source, pool, cell, seconds, rounds=6):
    """-> True if SIB1 was read"""
    mhz = cell["mhz"]
    lo = middle(mhz)

    def mark(rest):
        try:
            data, end = source.record(lo, seconds)
        except LookupError:  # a folder has a limited number
            return None
        return end, pool.submit(read_middle, data, lo, cell, rest)

    for _ in range(4):
        first = mark(range(0, 6 << 13, 1024))
        m = first and first[1].result()
        if m:
            break
    else:
        print("  the MIB could not be read")
        return False
    clock = Clock((first[0], m))
    blocks, extended, ng = coding.mib_fields(m["rest"])
    cell.update(blocks=blocks, antennas=m["antennas"], phich=(extended, ng))
    width = {6: 1.4}.get(blocks, blocks / 5)
    print(
        "  channel width %g MHz, %d antennas (MIB, %.0f sigma)" % (width, m["antennas"], m["sigma"])
    )
    half = 0.09 * blocks + 0.02
    pieces = list(range(round(mhz - half), round(mhz + half) + 1))
    total = np.zeros((4, 14, 12 * blocks), complex)
    marks, waiting, jobs = [], [], []

    def work(wait=False):
        """starts with the records that have a finished mark behind them, or with all"""
        while marks and (wait or marks[0][1].done()):
            end, found = marks.pop(0)
            if found.result():
                clock.add(end, found.result())
        until = float("inf") if wait else clock.marks[-1][0]
        while waiting and waiting[0][2] < until:
            f, data, end = waiting.pop(0)
            guess, ppm = clock.guess(end, 2 * len(data)), clock.at(end)[0]
            jobs.append((end, pool.submit(read_piece, data, f, cell, guess, ppm)))

    for turn in range(rounds):
        try:
            for i, f in enumerate(pieces):
                waiting.append((f, *source.record(f, seconds)))
                if i % 5 == 4 or i == len(pieces) - 1:
                    marks += filter(None, [mark([m["rest"]])])
                work()
                print("\r  recording, %d of %d " % (i + 1, len(pieces)), end="", flush=True)
        except LookupError as e:
            print("\n  " + str(e))
            return False
        work(wait=True)
        n = 0
        for end, job in jobs:
            if job.result():
                before, seen, x = job.result()
                frames = clock.number(end, before) + np.arange(len(x))
                for j in range(4):
                    total[j][:, seen] += x[frames % 8 == 2 * j].sum(0)
                n += 1
        jobs.clear()
        ppm = clock.marks[-1][1]
        print("\r  received %d of %d pieces, crystal %+.2f ppm" % (n, len(pieces), ppm))
        bits, where = read_sib1(total, cell)
        s = coding.sib1_fields(bits) if bits is not None else None
        if s:
            names = ", ".join(s["networks"])
            print("  network %s, area %d, cell %d" % (names, s["area"], s["cell"]))
            station = s["cell"] >> 8, s["cell"] & 255
            print("  (base station %d, sector %d), band %d" % (*station, s["band"]))
            return True
        if where is not None:  # only the pieces with the message again
            f = mhz + phy.tones(blocks)[12 * where + 6]
            pieces = sorted({round(v + d) for v in f for d in (-0.08, 0.08)})
        print("  SIB1 not read" + (", once more" if turn < rounds - 1 else ""))
    return False


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    a.add_argument("port", help="serial port of the board, or a folder made with --save")
    a.add_argument("mhz", nargs="?", type=float, help="middle of the channel")
    a.add_argument("--range", nargs=2, type=int, default=(2620, 2690), metavar="MHZ")
    a.add_argument("--seconds", type=float, default=6, help="length of each record")
    a.add_argument("--save", type=Path, help="keep the records in this folder")
    a = a.parse_args()
    source = Folder(Path(a.port)) if os.path.isdir(a.port) else Board(a.port, a.save)
    with ProcessPoolExecutor(max(1, min(8, (os.cpu_count() or 4) - 2))) as pool:
        if a.mhz:
            mhz, cells = round(a.mhz, 1), []
            data = source.record(middle(mhz), a.seconds)[0]
            data = data[: int(CHECK * BYTES)]
            wide = np.arange(-CRYSTAL, CRYSTAL + 1, 2.5)
            found = phy.find_pss(phy.unpack(data), middle(mhz), [mhz], wide)
            cells = [c for c in [check_cell(data, middle(mhz), found[0])] if c]
        else:
            cells = search(source, pool, *a.range)
        if not cells:
            print("no cell found")
        for c in cells:
            print("%.1f MHz: cell number %d (PCI), %.0f sigma" % (c["mhz"], c["pci"], c["sss"]))
            read_cell(source, pool, c, a.seconds)
        source.close()


if __name__ == "__main__":
    main()
