"""Optional checks of compiled chip programs, without a board.

Install unicorn 2 for Python, put arm-none-eabi-nm on PATH, then run
python tests/emulate.py build
after building examples with -DCYW_GUARD=1. The clock and radio are simulated.
"""

from pathlib import Path
import re
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC


class Chip:
    def __init__(self, folder, name):
        base = Path(sys.argv[1]) / folder / (name + "_chip") / name
        symbols = subprocess.check_output(["arm-none-eabi-nm", base.with_suffix(".elf")], text=True)
        self.at = {k: int(a, 16) for a, k in re.findall(r"^([0-9a-f]+) \w (\S+)$", symbols, re.M)}
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.cpu.mem_map(0, 0x80000)
        self.cpu.mem_map(0xE0000000, 0x10000)
        self.cpu.mem_write(0, base.with_suffix(".bin").read_bytes())

    def read(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def write(self, address, value):
        self.cpu.mem_write(address, (value & 0xFFFFFFFF).to_bytes(4, "little"))

    def call(self, name, *args):
        for i, x in enumerate(args):
            self.cpu.reg_write(UC_ARM_REG_R0 + i, x)
        self.cpu.reg_write(UC_ARM_REG_SP, 0x70000)
        self.cpu.reg_write(UC_ARM_REG_LR, 0x78001)
        self.cpu.emu_start(self.at[name] | 1, 0x78000, count=3000000)
        assert self.cpu.reg_read(UC_ARM_REG_PC) == 0x78000, name
        return self.cpu.reg_read(UC_ARM_REG_R0)


def timing():
    c = Chip("host_log", "check")
    for mhz in (60, 80, 96, 120, 137, 160, 192):
        c.write(0xD0, mhz)  # CYW_BOX->mhz
        for us in (1, 90000, 99999, 100000, 250000, 20000000):
            c.call("cyw_timer", us, 0)
            reload = c.read(0xE000E014)
            parts = c.read(c.at["timer_parts"])
            assert reload < 1 << 24 and 0 <= mhz * us - (reload + 1) * parts < parts, (mhz, us)

    def tick(cpu, access, address, size, value, data):
        c.write(address, c.read(address) + 9600)

    c.cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=0xE0001004, end=0xE0001007)
    for mhz, us in [(192, 5000000), (160, 6000000), (96, 10000000)]:
        c.write(0xD0, mhz)
        assert us <= c.call("delay_us", us) < us + 1000, (mhz, us)

    # Reading one character beyond the precision would leave mapped RAM.
    c.cpu.mem_write(0x50000, b"%.3s\0")
    c.cpu.mem_write(0x7FFFD, b"abc")
    assert c.call("printf", 0x50000, 0x7FFFD) == 3


def radio():
    c = Chip("monitor", "mon")
    assert c.call("cyw_radio_tune_hz", 0) == 2**32 - 18
    for n in (0, 65536):
        assert c.call("cyw_radio_level", n) == 0

    c = Chip("ble_long_range", "ble_long_range")
    for s in (0, 1, 4, 10, 255):
        c.write(0x50000, s << 8)  # lr_advertisement_t.s
        assert c.call("send", 0, s, 257, 0x50000) == 2**32 - 15
        assert c.call("advertise", 0x50000) == 2**32 - 15


def stream():
    c = Chip("sdr", "cyw_stream")
    c.cpu.mem_map(0x18001000, 4096)  # capture position
    c.cpu.mem_write(c.at["on"], b"\x01")
    c.write(c.at["b"], 512)

    def fail(cpu, address, size, data):
        cpu.reg_write(UC_ARM_REG_R0, 2**32 - 18)  # CYW_E_TUNE
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    addr = c.at["cyw_radio_tune_hz"]
    c.cpu.hook_add(UC_HOOK_CODE, fail, begin=addr, end=addr)
    assert c.call("tune_at", 256, 2440000000) == 2**32 - 18
    assert c.cpu.mem_read(c.at["on"], 1) == b"\0"
    assert c.read(c.at["health"] + 24) == 2**32 - 18


if __name__ == "__main__":
    timing()
    radio()
    stream()
    print("Chip tests passed")
