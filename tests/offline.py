"""Run without a board: python tests/offline.py. Needs GCC and arm-none-eabi-gcc."""

import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "python"))
with patch.dict(sys.modules, serial=Mock()):
    from cyw import Chip, Program, CywError, ERR


class Monitor(unittest.TestCase):
    def setUp(self):
        self.c = Chip.__new__(Chip)
        self.c.write = Mock()
        self.c.w32 = Mock()

    def test_monitor_gone(self):
        self.c._prog = object()
        self.c._ops = 0x5400
        for f in (self.c.phy, self.c.rom):
            with self.assertRaisesRegex(CywError, "monitor"):
                f(1)
        self.c.write.assert_not_called()

    def test_error_texts(self):
        codes = re.findall(r"CYW_E_\w+ = -(\d+)", (ROOT / "include/cyw/error.h").read_text())
        self.assertEqual(list(map(int, codes)), list(range(1, len(ERR))))

    def test_bad_queue(self):
        p = Program(self.c, None, False)
        p.queues = {"jobs": (0x400, 4, 3)}
        for indices in [(4, 0), (0, 4)]:
            self.c.read = Mock(side_effect=[struct.pack("<II", *indices)])
            with self.assertRaisesRegex(CywError, "queue"):
                p.pop("jobs")
        self.c.w32.assert_not_called()

    def test_hci_ring(self):
        c = self.c
        c._hci = 0
        c._kick = Mock()
        c.r32 = Mock(side_effect=[4092, 0])
        with self.assertRaisesRegex(CywError, ERR[9]):
            c.hci_send(2, bytes(4089))
        with patch("time.monotonic", side_effect=[0, 1]):
            with self.assertRaisesRegex(CywError, ERR[8]):
                c.hci_send(2, b"x")
        c.write.assert_not_called()
        c.w32.assert_not_called()
        c._kick.assert_not_called()
        c.r32 = Mock(side_effect=[4092, 0, 8])  # room after the firmware consumes a packet
        c.hci_send(2, b"x")
        self.assertEqual([x.args for x in c.write.call_args_list],
                         [(4092, bytes([1, 0, 0, 2])), (0, b"x\0\0\0")])
        c.w32.assert_called_once_with(0x2000, 4)
        c._kick.assert_called_once()

    def test_ble_duplicates(self):
        # Same address, then an extra byte, then a different header with the same data.
        for packet, kind in [
            ("000102030405000038d65e", 2),
            ("000102030405060048eeee", 2),
            ("000102030405060058b687", 4),
        ]:
            words = struct.unpack("<11I", bytes.fromhex(packet).ljust(44, b"\0"))
            self.c.r32 = Mock(side_effect=words * 2)
            self.assertEqual(self.c.bt_adv_recv()[0], kind)
            self.assertIsNone(self.c.bt_adv_recv())


class Board:
    """The primitives of Chip on a memory of words. Notes every access, answers like the chip."""

    BT, BOX, HCI = 0x19000000, 0x7FFC0, 0x70000

    def __init__(self):
        self.c = c = Chip.__new__(Chip)
        self.mem, self.trace = {}, []
        c.r32 = c.r16 = self.r32
        c.w32 = c.w16 = self.w32
        c.read, c.write, c.call = self.read, self.write, self.call
        c._ops, c._air_seq = 0x5400, 5
        c.up = None

    def note(self, *what):
        self.trace.append(" ".join(w if isinstance(w, str) else hex(w) for w in what))

    def r32(self, a):
        a = Chip.addr(a)
        self.note("r", a)
        if a == self.BOX:  # the loader waits, then the program lives
            go = self.mem.get(a) == 0xC43B7001
            return 0xC43A11FE if go else 0xC43B7000 if self.mem.get(self.BT + 0x204164) else 0
        if a == self.BOX + 24:
            return self.mem.get(self.BOX + 20, 0)
        if a == 0x18000C7C:
            return 1 << 24
        return self.mem.get(a, 0)

    def w32(self, a, v):
        a = Chip.addr(a)
        self.note("w", a, v)
        self.mem[a] = v
        if a == self.HCI + 0x2000:  # a command went in: its answer comes out
            op = self.mem[self.HCI + self.sent + 4] & 0xFFFF
            at = self.mem.get(self.HCI + 0x2008, 0)
            self.mem[self.HCI + 0x1000 + at] = 6 | 4 << 24
            self.mem[self.HCI + 0x1004 + at] = 0x0E | 4 << 8 | 1 << 16 | (op & 0xFF) << 24
            self.mem[self.HCI + 0x1008 + at] = op >> 8
            self.mem[self.HCI + 0x2008] = (at + 12) % 0x1000
            self.sent = v
            if op in (0x201D, 0x201E):
                self.mem[self.BT + 0x318B70] = 0x71764129

    sent = 0

    def read(self, a, n):
        self.note("read", a, n)
        return b"".join(struct.pack("<I", self.mem.get(a + i, 0)) for i in range(0, n, 4))[:n]

    def write(self, a, d):
        self.note("write", a, len(d), *([bytes(d).hex()] if len(d) <= 20 else []))
        d = bytes(d) + bytes(-len(d) % 4)
        for i in range(0, len(d), 4):
            self.mem[a + i] = struct.unpack_from("<I", d, i)[0]

    def call(self, *a, timeout=1.0):
        self.note("call", *a)
        return 0

    def heard(self, d):
        d = bytes(d) + bytes(-len(d) % 4)
        for i in range(0, len(d), 4):
            self.mem[self.BT + 0x370A00 + i] = struct.unpack_from("<I", d, i)[0]


class Trace(unittest.TestCase):
    """Every address and value that cyw.py sends for Bluetooth, the log and the radio. The names
    come from regs/registers.csv and include/cyw/box.h; tests/cyw_trace.txt has the numbers.
    After a wanted change: CYW_TRACE=write python tests/offline.py Trace"""

    def test_trace(self):
        out = []

        def part(name):
            b = Board()
            out.append("# " + name)
            out.append(b.trace)
            return b, b.c

        b, c = part("program on the Bluetooth CPU")
        p = c.bt_load(bytes(40))
        c.bt_call(0x200101, 1, 2, 3, 4)
        c.bt_set_mhz(96)
        c.bt_box()
        p.log()
        Program(c, None, False).log()

        b, c = part("Bluetooth firmware")
        with tempfile.TemporaryDirectory() as t:
            fw = bytes([1, 65, 0, 2, 0, 0, 4, 0x00, 0x20, 8, 0, 0, 0, *range(8),
                        4, 0x41, 0x64, 0, 1, 0, 0x20, 0, 0, 0, 0, 1])
            (Path(t) / "fw.h").write_text("x[] = {%s};" % ",".join("0x%02x" % v for v in fw))
            c.bt_firmware(Path(t) / "fw.h", b.HCI)
        c.hci_send(2, b"abcde")
        c.hci(0x1001)
        c.bt_air_whiten = True
        c.bt_air_send(2440, 0x12345678, b"hello")
        c.bt_air_send(2440, 0x12345678, b"again")
        d = bytes([3, 9, 1, 2, 3])
        b.heard(d + bytes(3) + Chip._air_crc(bytes([2, 5]) + d))
        c.bt_air_listen(2442, 0x12345678)
        self.assertIsNone(c.bt_air_recv())
        b.mem[b.BT + 0x318B98] = 5 << 8 | 2  # on the air right now
        self.assertEqual(c.bt_air_recv(), b"\1\2\3")
        c.bt_adv_send(2402, "c4:0d:f0:43:43:11", b"\2\1\6")
        c.bt_adv_listen(2426)
        b.heard(bytes.fromhex("000102030405000038d65e"))
        self.assertEqual(c.bt_adv_recv()[0], 2)
        c.bt_air_stop()

        b, c = part("monitor")
        c._prog = None
        c.iq_fix(3, -2)
        c.busy(-80, 2)

        text = "\n".join(l for x in out for l in ([x] if isinstance(x, str) else x)) + "\n"
        golden = ROOT / "tests/cyw_trace.txt"
        if os.environ.get("CYW_TRACE") == "write":
            golden.write_text(text)
        self.assertEqual(text.splitlines(), golden.read_text().splitlines())


class Build(unittest.TestCase):
    def test_generator(self):
        with tempfile.TemporaryDirectory() as t:
            src = Path(t) / "demo.c"
            text = '#include "cyw_chip.h"\nCYW_CALL(int, f, int e, int bits[1]) { *bits = e; return e; }\n'
            src.write_text(text)
            cmd = [sys.executable, ROOT / "tools/chip_build.py", "--c", src]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("--out", r.stderr)
            self.assertEqual(src.read_text(), text)
            out = Path(t) / "build"
            subprocess.run([*cmd, "--out", out], check=True)
            subprocess.run(["arm-none-eabi-gcc", "-Iinclude", "-fsyntax-only", "-Werror",
                            out / "demo.c"], cwd=ROOT, check=True)

    def test_host(self):
        with tempfile.TemporaryDirectory() as t:
            exe = Path(t) / ("host.exe" if os.name == "nt" else "host")
            subprocess.run([
                "gcc", "-std=c11", "-O2", "-Wall", "-Itests/mock", "-Iinclude", "-Ihost",
                "tests/host.c", "host/cyw_program.c", "host/cyw_hci.c", "host/cyw_bt_air.c",
                "-o", exe,
            ], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_ble_bare(self):
        with tempfile.TemporaryDirectory() as t:
            exe = Path(t) / ("gatt.exe" if os.name == "nt" else "gatt")
            subprocess.run([
                "gcc", "-std=c11", "-O2", "-Wall", "-Werror", "-fsanitize=undefined",
                "-fsanitize-undefined-trap-on-error", "-Iexamples/ble_bare",
                "tests/gatt.c", "examples/ble_bare/gatt.c", "-o", exe,
            ], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_classic_bare(self):
        with tempfile.TemporaryDirectory() as t:
            exe = Path(t) / ("classic.exe" if os.name == "nt" else "classic")
            subprocess.run([
                "gcc", "-std=c11", "-O2", "-Wall", "-Werror", "-fsanitize=undefined",
                "-fsanitize-undefined-trap-on-error", "-Iexamples/classic_bare",
                "tests/classic.c", "examples/classic_bare/proto.c", "-o", exe,
            ], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)


class Docs(unittest.TestCase):
    def test_agents_paths(self):  # the files and folders that AGENTS.md names exist
        tops = "chip docs examples include modules python regs template tests tools".split()
        text = (ROOT / "AGENTS.md").read_text(encoding="utf-8")
        names = set(re.findall(r"`((?:%s)/[\w./-]*)`" % "|".join(tops), text))
        self.assertGreater(len(names), 40)
        self.assertEqual([n for n in sorted(names) if not (ROOT / n).exists()], [])


if __name__ == "__main__":
    unittest.main()
