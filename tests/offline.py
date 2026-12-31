"""Run without a board: python tests/offline.py. Needs GCC and arm-none-eabi-gcc."""

import os
from pathlib import Path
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


if __name__ == "__main__":
    unittest.main()
