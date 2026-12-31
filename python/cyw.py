"""Work inside the CYW43439 of a Pico W from a PC. The Pico runs examples/monitor.

from cyw import Chip
c = Chip("COM5"); c.up(96)
hex(c.r32("CC_CHIP_ID"))                      # names from regs/registers.csv, or plain addresses
c.radio(); c.tune(2437); c.gain(22)
c.phy("PHY_GAIN_DIG"), c.lo("RADIO_LO_MHZ")
iq = c.capture()                              # 8192 complex samples at 20 MS/s (numpy)

Your own program instead of the monitor, built with: python tools/chip_build.py blink.c
p = c.load("blink.bin")                       # Bluetooth CPU: chip_build.py --bt, c.bt_load()
p.blink(100)                                  # a function made with CYW_CALL in blink.c
print(p.log())                                # what it printed
"""

import csv, json, os, pathlib, re, struct, time
import serial

ERR = [
    "ok",
    "no free PIO or DMA",
    "the chip does not answer",
    "chip clock did not start",
    "another chip than CYW43439",
    "clock out of range",
    "the program did not start",
    "the program crashed",
    "no answer in time, the program is still busy or hangs",
    "the program is too big",
    "the Bluetooth CPU keeps its program or firmware until the next up()",
    "a program with WIFI needs cyw_wifi, one without needs cyw_host",
    "the Wi-Fi firmware does not run yet",
    "the program does not run",
    "the program is still busy with the call before",
    "outside of the array",
    "a chip with another ROM, the radio is not known there",
    "the radio did not start",
    "the radio cannot tune to this frequency",
    "wait for a function that was not started, or that was collected",
    "the chip does not answer on the bus any more, what was read is wrong; up() cures it",
    "no transmitting on this frequency, only from 2400 to 2483 MHz",
    "the chip was reset by its watchdog; up() starts it again",
]
BASE = {
    "CORE": 0x18000000,
    "WRAP": 0,
    "CC": 0x18000000,
    "PMU": 0x18000000,
    "SOCSRAM": 0x18004000,
    "MAC": 0x18001000,
    "PHY": 0,
    "RADIO": 0,
    "BT": 0x19000000,  # as the host and the Wi-Fi CPU see the Bluetooth CPU
}
PRE = {"CORE": "", "WRAP": ""}
REG = {}
FIELD = {}
_here = pathlib.Path(__file__).resolve().parent.parent / "regs"


def _rows(name):
    with (_here / name).open(encoding="utf-8", newline="") as f:
        yield from csv.DictReader(f)


for _r in _rows("registers.csv"):
    if _r["space"] not in BASE:
        continue
    _n = PRE.get(_r["space"], _r["space"] + "_") + _r["reg"]
    REG[_n] = BASE[_r["space"]] + int(_r["addr"], 0)
    if _r["bits"]:
        _p = [int(x) for x in _r["bits"].split(":")]
        FIELD[_n + "." + _r["field"]] = (_p[-1], ((1 << (_p[0] - _p[-1] + 1)) - 1) << _p[-1])
ROM = {r["name"]: int(r["addr"], 0) for r in _rows("rom.csv")}
# The memory layout that programs and the host share: CYW_BT_BOX_ADDR and so on
BOX_H = (_here.parent / "include/cyw/box.h").read_text(encoding="utf-8")
LAYOUT = {n: int(v, 16) for n, v in re.findall(r"#define (CYW_\w+)[\s\\]+0x(\w+?)u\b", BOX_H)}
RUN, RADIO, TUNE, GAIN, POWER, CAPTURE, CALL, PHY, HASH, TEMPERATURE = range(1, 11)
R32, W32, R16, W16, PHY_R, PHY_W, PHY_M, RADIO_R, RADIO_W, US = range(10)


class CywError(Exception):
    pass


BOX = "state fault_pc fault_status fault_addr mhz seq done cmd a b c d result beat user0 user1".split()
LOG_BYTES = LAYOUT["CYW_LOG_BYTES"]


class Program:
    """A running program.

    p.blink(100)              its CYW_CALL functions, also with timeout=5.0
    p.log()                   what it printed since the last time
    p.read("table")           a global variable, as bytes; p.write("table", data)
    p.pop("lines")            what waits in a CYW_QUEUE, a list of bytes, the oldest first
    p.data                    addresses and sizes of all of them
    """

    def __init__(p, chip, name, bt):
        p.chip, p._bt, p.name = chip, bt, "program"
        p.calls, p.data, p._lines, p._out = {}, {}, [], 0
        if isinstance(name, (str, os.PathLike)):
            p.name = pathlib.Path(name).stem
            info = pathlib.Path(name).with_suffix(".json")
            if info.exists():
                i = json.loads(info.read_text())
                if i["bt"] != bt:
                    raise CywError(
                        "built for the %s CPU, use %s"
                        % (("Bluetooth", "bt_load()") if i["bt"] else ("Wi-Fi", "load()"))
                    )
                p.calls, p.data, p._lines = i["calls"], i["data"], i["lines"]
                p.queues = i["queues"]

    def __getattr__(p, name):
        if name.startswith("_") or name not in p.__dict__.get("calls", {}):
            if name in p.__dict__.get("data", {}):
                raise AttributeError("'%s' is a variable, use read() and write()" % name)
            raise AttributeError(
                "%s has no CYW_CALL function '%s', only: %s"
                % (p.__dict__.get("name"), name, ", ".join(p.__dict__.get("calls", {})))
            )
        f = p.calls[name]

        def call(*args, timeout=1.0):
            wanted = [a for a in f["arguments"] if a[2] != "out"]
            if len(args) != len(wanted):
                raise TypeError(
                    "%s(%s)" % (name, ", ".join("%s %s" % (t, n) for t, n, _ in wanted))
                )
            left, bits = list(args), []
            for (t, n, kind), place in zip(f["arguments"], f["places"]):
                a = None if kind == "out" else left.pop(0)
                if kind == "in":
                    if len(a) != place[1]:
                        raise TypeError("%s: %s has %d bytes" % (name, n, place[1]))
                    p.chip.write(place[0], bytes(a))
                bits.append(
                    place[0]
                    if place
                    else struct.unpack("<I", struct.pack("<f", a))[0]
                    if t == "float"
                    else int(a) & 0xFFFFFFFF
                )
            v = (p.chip.bt_call if p._bt else p.chip.call)(f["address"], *bits, timeout=timeout)
            back = [p.chip.read(*x) for a, x in zip(f["arguments"], f["places"]) if a[2] == "out"]
            if back:  # structures and arrays come back as bytes, a returned value is the last one
                value = result(v)
                back += [] if f["returns"] == "void" else [value]
                return back[0] if len(back) == 1 else tuple(back)
            return result(v)

        def result(v):
            t = f["returns"]
            if t == "void":
                return None
            if t == "float":
                return struct.unpack("<f", struct.pack("<I", v))[0]
            if t == "bool":
                return bool(v & 0xFF)
            size = 8 if "8" in t or t == "char" else 16 if "16" in t or "short" in t else 32
            v &= (1 << size) - 1
            signed = not t.startswith(("u", "size")) and t != "char"
            return v - (1 << size) if signed and v >> (size - 1) else v

        return call

    def read(p, name, start=0, size=None):  # a global variable or a part of it, as bytes
        a, n = p.data[name]
        return p.chip.read(a + start, n - start if size is None else size)

    def write(p, name, data):
        if len(data) > p.data[name][1]:
            raise CywError("%s has %d bytes" % (name, p.data[name][1]))
        p.chip.write(p.data[name][0], data)

    def pop(p, name):
        at, size, length = p.queues[name]
        i, o = struct.unpack("<2I", p.chip.read(at, 8))
        if i > length or o > length:
            raise CywError(f"{name}: invalid queue indices {i}, {o}")
        items = []
        while o != i:
            items.append(p.chip.read(at + 16 + o * size, size))
            o = (o + 1) % (length + 1)
        p.chip.w32(at + 4, o)
        return items

    def log(p):  # what it printed since the last call
        at = LAYOUT["CYW_BT_LOG_ADDR" if p._bt else "CYW_LOG_ADDR"]
        n = p.chip.r32(at)
        text = p.chip.read(at + 4, LOG_BYTES)
        lost = n - p._out > LOG_BYTES
        new = bytes(text[i % LOG_BYTES] for i in range(max(p._out, n - LOG_BYTES), n))
        p._out = n
        return ("... some text lost ...\n" if lost else "") + new.decode(errors="replace")

    def _line(p, a):
        for i, (b, f, l, _) in enumerate(p._lines):
            if b <= a and l and (i + 1 == len(p._lines) or a < p._lines[i + 1][0]):
                return "%s:%d" % (f, l)
        return None

    def _function(p, a):
        return max((l[0] for l in p._lines if l[0] <= a and l[3]), default=0) if p._line(a) else 0

    def _crash(p, b):
        # lr says who called this function, or only where this function made its last call
        s, lr = b["fault_status"], (b["result"] & ~1) - 2
        calls = [b[i] for i in "abcd" if b[i] != lr]
        if p._function(lr) != p._function(b["fault_pc"]):
            calls.insert(0, lr)
        calls = [l for l in map(p._line, calls) if l and not l.startswith("start.c")]
        why = (
            "division by zero"
            if s >> 25 & 1
            else "address not a multiple of 4"
            if s >> 24 & 1
            else "nothing answers at address 0x%x" % b["fault_addr"]
            if s >> 9 & 1
            else "here or just before, a write to an address where nothing answers"
            if s >> 10 & 1
            else "not an instruction, a wrong function pointer or an overwritten stack"
            if s >> 8 & 1 or s >> 16 & 7
            else "status 0x%x" % s
        )
        return CywError(
            "%s crashed at %s: %s%s"
            % (
                p.name,
                p._line(b["fault_pc"]) or "address 0x%x" % b["fault_pc"],
                why,
                ", called from " + ", ".join(calls) if calls else "",
            )
        )


class Chip:
    def __init__(c, port):
        c.s = serial.Serial(port, 115200, timeout=5)
        c.s.reset_input_buffer()
        c.s.write(b"?")
        m, c._ops, c._smp = c._ans("<III")
        if m != 0x33575943:
            raise CywError("no monitor on %s, or an old one" % port)

    def _get(c, n):
        d = c.s.read(n)
        if len(d) != n:
            raise CywError("the Pico does not answer")
        return d

    def _ans(c, fmt=""):
        (e,) = struct.unpack("<i", c._get(4))
        if fmt and (not e or fmt == "<I" and c._both):
            d = c._get(struct.calcsize(fmt))
        c._both = False
        if e == -7:
            raise (c._prog or Program(c, None, False))._crash(c.box())
        if e:
            raise CywError(ERR[-e])
        return struct.unpack(fmt, d) if fmt else None

    _bt_used = False  # since up()
    _prog = _bt_prog = None
    _both = False  # answers that carry a value even with an error

    @staticmethod
    def addr(a):
        return REG[a] if isinstance(a, str) else a

    def up(c, mhz=96):
        c._bt_used = False
        c._air = c._adv_last = None
        c._prog = c._bt_prog = None  # no own program, so the monitor runs
        c.s.write(b"U" + struct.pack("<I", mhz))
        c._both = True
        return c._ans("<I")[0] / 1000  # power cycle; ms it took

    def down(c):
        c.s.write(b"D")
        c._ans()

    # from the Pico, over the bus
    def r32(c, a):
        c.s.write(b"R" + struct.pack("<IB", c.addr(a), 4))
        return c._ans("<I")[0]

    def r16(c, a):
        c.s.write(b"R" + struct.pack("<IB", c.addr(a), 2))
        return c._ans("<I")[0]

    def w32(c, a, v):
        c.s.write(b"W" + struct.pack("<IBI", c.addr(a), 4, v))
        c._ans()

    def w16(c, a, v):
        c.s.write(b"W" + struct.pack("<IBI", c.addr(a), 2, v))
        c._ans()

    def read(c, a, n):
        c.s.write(b"r" + struct.pack("<II", a, n))
        c._ans()
        d = c._get(n)
        c._ans()  # known only after the data
        return d

    def write(c, a, d):
        c.s.write(b"w" + struct.pack("<II", a, len(d)) + d)
        c._ans()

    def box(c):
        c.s.write(b"x")
        c._ans()
        return dict(zip(BOX, struct.unpack("<16I", c._get(64))))

    # programs
    def load(c, image):  # path or bytes -> Program; the monitor is gone until the next up()
        c._prog = p = Program(c, image, False)
        d = image if isinstance(image, bytes) else open(image, "rb").read()
        d += bytes(-len(d) % 4)
        c.s.write(b"l" + struct.pack("<I", len(d)) + d)
        c._ans()
        return p

    def call(c, cmd, a=0, b=0, d=0, e=0, timeout=1.0):  # a command with a number, see cyw_command()
        c.s.write(b"c" + struct.pack("<6I", cmd, a, b, d, e, max(1, int(timeout * 1000))))
        c._both = True
        return c._ans("<I")[0]

    def _need_monitor(c):
        if c._prog:
            raise CywError(
                "this needs the monitor, but your program runs instead; up() brings it back"
            )

    def _mon(c, *a, **k):
        c._need_monitor()
        return c.call(*a, **k)

    # from inside the chip, through the monitor
    # A program on the Bluetooth CPU (built with BT). The mailbox is in the Wi-Fi RAM, see box.h; the monitor goes on. Once after each up().
    BT = LAYOUT["CYW_BT_WINDOW"]
    BT_BOX = LAYOUT["CYW_BT_BOX_ADDR"]

    @classmethod
    def _bt_box(c, field):  # address of a field of the mailbox
        return c.BT_BOX + 4 * BOX.index(field)

    def _bt_state(c, want):
        t = time.time()
        while (s := c.r32(c.BT_BOX)) != want:
            if s == LAYOUT["CYW_FAULT"]:
                raise c._bt_prog._crash(c.bt_box())
            if time.time() - t > 1:
                raise CywError("the program did not start")

    def bt_load(c, image):  # path or bytes -> Program
        p = Program(c, image, True)
        if not isinstance(image, (bytes, bytearray)):
            image = open(image, "rb").read()
        image = bytes(image) + bytes(-len(image) % 4)
        words = re.findall(r"0x[0-9a-f]{8}", open(_here.parent / "host/bt_loader.h").read())
        if len(image) > LAYOUT["CYW_BT_RAM_BYTES"]:
            raise CywError("the program is too big")
        if c._bt_used or c.r32("BT_HOOK"):
            raise CywError(ERR[10])
        c.write(c.BT_BOX, struct.pack("<16I", 0, 0, 0, 0, 48, *[0] * 11))
        c.w32(LAYOUT["CYW_BT_LOG_ADDR"], 0)  # what it printed
        c._bt_prog = p
        c._bt_seq = 0
        c._bt_used = True
        loader = LAYOUT["CYW_BT_RAM2"]
        c.write(c.BT + loader, struct.pack("<%dI" % len(words), *[int(w, 16) for w in words]))
        c.w32("BT_HOOK", loader | 1)
        c._bt_state(LAYOUT["CYW_BT_WAITS"])
        c.write(c.BT + LAYOUT["CYW_BT_RAM"], image)
        c.w32(c.BT_BOX, LAYOUT["CYW_BT_GO"])
        c._bt_state(LAYOUT["CYW_ALIVE"])
        return p

    def bt_set_mhz(c, mhz):  # 24 to 120, while a program runs on the Bluetooth CPU
        if not 24 <= mhz <= 120:
            raise CywError(ERR[5])
        c.w32(c._bt_box("mhz"), max(mhz, c.r32(c._bt_box("mhz"))))
        c.w32("BT_PLL_MULTIPLY", 1 << 24 | (mhz * 655360 + 187) // 374)
        c.w32(c._bt_box("mhz"), mhz)

    def bt_box(c):
        return dict(zip(BOX, struct.unpack("<16I", c.read(c.BT_BOX, 64))))

    def bt_call(c, cmd, a=0, b=0, d=0, e=0, timeout=1.0):
        c.write(c._bt_box("cmd"), struct.pack("<5I", cmd, a, b, d, e))
        c._bt_seq += 1
        c.w32(c._bt_box("seq"), c._bt_seq)
        t = time.time()
        while c.r32(c._bt_box("done")) != c._bt_seq:
            if c.r32(c.BT_BOX) == LAYOUT["CYW_FAULT"]:
                c._bt_state(0)
            if time.time() - t > timeout:
                raise CywError(ERR[8])
        return c.r32(c._bt_box("result"))

    # The official Bluetooth firmware instead, driven with HCI packets, see include/cyw/bluetooth.h. The monitor goes on.
    HCI = LAYOUT["CYW_HCI_BYTES"]

    def bt_firmware(
        c, header=None, buffer=0x70000
    ):  # header: cyw43_btfw_43439.h, found through PICO_SDK_PATH if not given
        header = header or os.path.join(
            os.environ["PICO_SDK_PATH"], "lib/cyw43-driver/firmware/cyw43_btfw_43439.h"
        )
        f = bytes(
            int(x, 16)
            for x in re.findall(
                r"0x([0-9a-fA-F]{2})\b", open(header).read().split("{", 1)[1].split("}")[0]
            )
        )
        if c._bt_used or c.r32("BT_HOOK"):
            raise CywError(ERR[10])
        c._bt_used = True
        p = f[0] + 2
        high = 0
        blocks = []
        while p < len(f) and f[p + 3] != 1:
            n, a, t = f[p], high | f[p + 1] << 8 | f[p + 2], f[p + 3]
            d = f[p + 4 : p + 4 + n]
            p += 4 + n
            if t == 4:
                high = d[0] << 24 | d[1] << 16
            elif blocks and blocks[-1][0] + len(blocks[-1][1]) == a:
                blocks[-1][1] += d
            else:
                blocks.append([a, bytearray(d)])
        c._hci = buffer
        c.write(buffer, bytes(c.HCI))
        c.w32("CC_BT_BUFFER", buffer)
        c.w32("BT_WLAN_PWRUP", 3)
        time.sleep(0.02)
        for a, d in sorted(blocks, key=lambda b: c.BT + b[0] == REG["BT_HOOK"]):
            c.write(
                c.BT + a, bytes(d) + bytes(-len(d) % 4)
            )  # the hook last, it starts the firmware
        t = time.time()
        while not c.r32("CC_BT_CTRL") & FIELD["CC_BT_CTRL.FW_READY"][1]:
            if time.time() - t > 1:
                raise CywError("the program did not start")
        c.write(buffer + 0x2000, bytes(16))
        c._ctl = c.r32("CC_BT_HOST_CTRL") | FIELD["CC_BT_HOST_CTRL.WAKE_BT"][1]
        c.w32("CC_BT_HOST_CTRL", c._ctl)
        time.sleep(0.02)
        c._ctl |= FIELD["CC_BT_HOST_CTRL.HOST_READY"][1]
        c._kick()

    def _kick(c):
        c._ctl ^= FIELD["CC_BT_HOST_CTRL.DATA_VALID"][1]
        c.w32("CC_BT_HOST_CTRL", c._ctl)

    def hci_send(c, kind, d):  # kind: 1 command, 2 ACL data
        if len(d) > 0x1000 - 8:  # header and one empty word to distinguish full from empty
            raise CywError(ERR[9])
        d = struct.pack("<I", len(d) | kind << 24) + d
        d += bytes(-len(d) % 4)
        i = c.r32(c._hci + 0x2000)
        end = time.monotonic() + 0.1
        while (c.r32(c._hci + 0x2004) - i - 4) % 0x1000 < len(d):
            if time.monotonic() >= end:
                raise CywError(ERR[8])
        n = min(len(d), 0x1000 - i)
        c.write(c._hci + i, d[:n])
        if n < len(d):
            c.write(c._hci, d[n:])
        c.w32(c._hci + 0x2000, (i + len(d)) % 0x1000)
        c._kick()

    def hci_recv(c):  # [(kind, packet)], kind 4 = event
        i, o = struct.unpack("<2I", c.read(c._hci + 0x2008, 8))
        out = []
        if i == o:
            return out
        m = c.read(c._hci + 0x1000, 0x1000) * 2
        e = i if i > o else i + 0x1000
        while o < e:
            (h,) = struct.unpack_from("<I", m, o)
            n = h & 0xFFFFFF
            out.append((h >> 24, m[o + 4 : o + 4 + n]))
            o += 4 + (n + 3) // 4 * 4
        c.w32(c._hci + 0x200C, i)
        c._kick()
        return out

    def hci(
        c, op, d=b"", timeout=1.0
    ):  # a command -> what it returns, first the status; other events are dropped
        c.hci_send(1, struct.pack("<HB", op, len(d)) + d)
        t = time.time()
        while time.time() - t < timeout:
            for k, e in c.hci_recv():
                if k == 4 and e[0] == 0x0E and e[3] | e[4] << 8 == op:
                    return e[5:]
        raise CywError(ERR[8])

    # Own packets on the Bluetooth radio, see cyw_bt_air_send() in include/cyw/bluetooth.h. After bt_firmware().
    AIR_CRC = 0x2F9C51
    _air = None

    def _air_test(c, send, mhz, address, crc=AIR_CRC, index=None):  # index: of the whitening
        if mhz < 2402 or mhz > 2480 or mhz & 1:
            raise CywError(ERR[15])
        if c._air != (send, mhz):
            if c._air:
                c.hci(0x201F)
            c._air = None
            if c.hci(0x201E if send else 0x201D, bytes([(mhz - 2402) // 2, 37, 2][: 3 if send else 1]))[0]:
                raise CywError(ERR[6])
            c._air = (send, mhz)
            c._air_sent = 37
            c._air_index = None
            t = time.time()  # the firmware sets the registers of its test packet a moment after it answers
            while c.r32("BT_LE_ACCESS_ADDRESS") != 0x71764129 and time.time() - t < 0.05:
                pass
            time.sleep(0.0002)
            c.w32("BT_LE_ACCESS_ADDRESS", 0)
        c.w32("BT_LE_ACCESS_ADDRESS", 0)  # nobody hears a packet that is half changed
        if send:
            time.sleep((c._air_sent * 8 + 250) * 1e-6)
        if index != c._air_index:
            if index is not None:
                c.w32("BT_LE_WHITEN_INDEX", index)
            both = FIELD["BT_LE_CONTROL.WHITEN_SEND"][1] | FIELD["BT_LE_CONTROL.WHITEN_HEARD"][1]
            v = c.r32("BT_LE_CONTROL") & ~both
            c.w32("BT_LE_CONTROL", v if index is None else v | both)
            c._air_index = index
        c.w32("BT_LE_CRC_START", crc)
        if not send:
            c.w32("BT_LE_ACCESS_ADDRESS", address)

    @staticmethod
    def _air_crc(d):
        s = Chip.AIR_CRC
        for b in d:
            for i in range(8):
                f = (s >> 23 ^ b >> i) & 1
                s = s << 1 & 0xFFFFFF ^ 0x65B * f
        return int("{:024b}".format(s)[::-1], 2).to_bytes(3, "little")

    def bt_air_send(c, mhz, address, data):  # sent again and again until the next call
        if len(data) > 250:
            raise CywError(ERR[9])
        c._air_test(True, mhz, address, index=(mhz - 2402) // 2 if c.bt_air_whiten else None)
        c._air_seq = (c._air_seq + 1) & 0xFF
        d = bytes([len(data), c._air_seq]) + bytes(data)
        d += bytes(-len(d) % 4)
        for i in range(0, len(d), 4):
            c.w32(REG["BT_LE_SEND"] + i, struct.unpack_from("<I", d, i)[0])
        c.w32("BT_LE_HEADER", (len(data) + 2) << 8 | 2)
        c.w32("BT_LE_ACCESS_ADDRESS", address)
        c._air_sent = len(data) + 2

    def _air_heard(c):  # length, number and data as they lie in the buffer, None = nothing whole
        for _ in range(3):
            w = c.r32("BT_LE_HEARD")
            n = w & 0xFF
            if n > 250:
                return None
            at = (n + 5) & ~3
            d = struct.pack("<I", w) + b"".join(
                struct.pack("<I", c.r32(REG["BT_LE_HEARD"] + i)) for i in range(4, at + 4, 4)
            )
            if c._air_crc(bytes([2, n + 2]) + d[: n + 2]) == d[at : at + 3]:
                return d[: n + 2]
        return None

    def bt_air_listen(c, mhz, address):
        c._air_test(False, mhz, address, index=(mhz - 2402) // 2 if c.bt_air_whiten else None)
        c._air_last = c._air_old = c._air_heard()  # the buffer keeps the last packet of an earlier listen

    def bt_air_recv(c):  # a message not returned before, or None
        d = c._air_heard()
        if d is None:
            return None
        if d == c._air_last:  # the old packet again, or is it on the air right now?
            if d != c._air_old or c.r32("BT_LE_HEADER_NOW") & 0xFFFF != d[0] + 2 << 8 | 2:
                return None
        c._air_last, c._air_old = d, None
        return d[2:]

    _air_seq = int(time.time() * 1000) & 0xFF
    bt_air_whiten = False  # whitening of these messages, the same on both sides

    # Bluetooth LE advertisements, see cyw_bt_adv_send()
    ADV = {2402: 37, 2426: 38, 2480: 39}

    def bt_adv_send(c, mhz, address, data):  # address "c4:0d:f0:43:43:11", data: up to 31 bytes
        if mhz not in c.ADV:
            raise CywError(ERR[15])
        if len(data) > 31:
            raise CywError(ERR[9])
        a = bytearray(bytes.fromhex(address.replace(":", ""))[::-1])
        a[5] |= 0xC0
        d = bytes(a) + bytes(data)
        c._air_test(True, mhz, 0, 0x555555, c.ADV[mhz])
        for i in range(0, len(d), 4):
            c.w32(REG["BT_LE_SEND"] + i, struct.unpack("<I", d[i : i + 4].ljust(4, b"\0"))[0])
        c.w32("BT_LE_HEADER", len(d) << 8 | 0x42)
        c.w32("BT_LE_ACCESS_ADDRESS", 0x8E89BED6)
        c._air_sent = len(d)

    def bt_adv_listen(c, mhz):
        if mhz not in c.ADV:
            raise CywError(ERR[15])
        c._air_test(False, mhz, 0x8E89BED6, 0x555555, c.ADV[mhz])

    @staticmethod
    def _adv_length(d):  # the header is not in the buffer: which length and first byte fit the CRC
        def back(s, b):
            for k in range(7, -1, -1):
                f = s & 1
                s = (s ^ (0x65B if f else 0)) >> 1 | (f ^ (b >> k & 1)) << 23
            return s

        for n in range(6, 38):
            at = (n + 3) & ~3
            s = int(format(int.from_bytes(d[at : at + 3], "little"), "024b")[::-1], 2)
            for b in d[:n][::-1]:
                s = back(s, b)
            s = back(s, n)
            for h in range(128):
                if not h & 0x19 and back(s, h) == 0x555555:
                    return n, h
        return 0, 0

    _adv_last = None

    def bt_adv_recv(c):  # (kind, address, data) that differs from the last one, or None
        d = b"".join(struct.pack("<I", c.r32(REG["BT_LE_HEARD"] + i)) for i in range(0, 44, 4))
        n, h = c._adv_length(d)
        if not n or c._adv_last == (h, d[:n]):
            return None
        c._adv_last = h, d[:n]
        return h & 15, d[5::-1].hex(":"), d[6:n]

    def bt_air_stop(c):
        if c._air:
            c.hci(0x201F)
        c._air = None

    def ops(c, l):  # [(op, address, value)] in one go -> values; at most 1024
        c._need_monitor()
        if len(l) > 1024:
            return c.ops(l[:1024]) + c.ops(l[1024:])
        c.write(c._ops, b"".join(struct.pack("<3I", o, c.addr(a), v & 0xFFFFFFFF) for o, a, v in l))
        c.faults = c.call(RUN, len(l))
        return list(struct.unpack("<%dI" % (3 * len(l)), c.read(c._ops, 12 * len(l))))[2::3]

    def chip_r32(c, a):
        return c.ops([(R32, a, 0)])[0]

    def chip_r16(c, a):
        return c.ops([(R16, a, 0)])[0]

    def phy(c, r, v=None, mask=None):  # read; write; write some bits
        r = c.addr(r)
        if v is None:
            return c.ops([(PHY_R, r, 0)])[0]
        c.ops([(PHY_W, r, v) if mask is None else (PHY_M, r, mask << 16 | v)])

    def lo(c, r, v=None):
        return c.ops([(RADIO_R, r, 0) if v is None else (RADIO_W, r, v)])[0]  # radio registers

    def get(c, name):  # one field, "PHY_GAIN_DIG.STEP"
        r = name.split(".")[0]
        s, m = FIELD[name]
        v = (
            c.phy(r)
            if r.startswith("PHY_")
            else c.lo(r)
            if r.startswith("RADIO_")
            else c.chip_r16(r)
            if m < 0x10000
            else c.chip_r32(r)
        )
        return (v & m) >> s

    def rom(c, f, *a):
        c._need_monitor()
        c.write(c._ops, struct.pack("<6I", *(list(a) + [0] * 6)[:6]))
        return c.call(CALL, ROM[f] if isinstance(f, str) else f)

    def phy_struct(c):
        return c._mon(PHY)  # first argument of the ROM functions with "phy"

    def rom_hash(c):
        return c._mon(HASH)

    def radio(c):
        e = c._mon(RADIO)
        if e:
            raise CywError(ERR[2**32 - e])

    def tune(c, mhz):
        us = c._mon(TUNE, round(mhz * 1e6))
        if us >> 31:
            raise CywError("no lock at %g MHz" % mhz)
        return us

    def gain(c, step, narrow=False):  # None = automatic; narrow: step 0 to 7, see cyw_radio_gain_narrow()
        c._mon(GAIN, 99 if step is None else step + 100 * narrow)
        if step is not None and getattr(c, "_iq", None):
            c.iq_fix(*c._iq)  # the monitor does not know the pair and sets 0 with every gain

    def iq_fix(c, a, b):  # see cyw_radio_iq_fix(); (0, 0) = off
        c._iq = (a, b)
        c.ops([(PHY_W, "PHY_IQ_FIX_A", a & 0x3FF), (PHY_W, "PHY_IQ_FIX_B", b & 0x3FF)])

    def temperature(c):  # of the chip, degrees Celsius; after radio()
        return c._mon(TEMPERATURE)

    def power(c, n=4096):
        return c._mon(POWER, n) / 16

    def busy(c, dbm=-85, n=1000):  # share of n reads with a busy channel, see cyw_radio_busy_level()
        clock = REG["MAC_WRAP"] + REG["AI_IOCTRL"]
        c.ops([(W32, clock, c.chip_r32(clock) | 2)])
        for r in ("PHY_ENERGY_OFF", "PHY_ENERGY_ON"):
            c.phy(r, (dbm & 255) << 8, 0xFF00)
        return sum(v >> 1 & 1 for v in c.ops([(PHY_R, "PHY_RX_STATE", 0)] * n)) / n

    def capture(
        c, event=0, after=4096, timeout=0.05
    ):  # numpy array, oldest first; None = the event did not come
        import numpy as np

        if c._mon(CAPTURE, event, after, int(timeout * 1e6), timeout=timeout + 1):
            return None
        w = np.frombuffer(c.read(c._smp, 32768), "<u4")
        s = lambda v: ((v & 0x1FFF).astype(np.int32) ^ 0x1000) - 0x1000
        return (s(w) + 1j * s(w >> 16)).astype(np.complex64)

    def bench(c):
        c.s.write(b"T")
        hz, w, r, bad = c._ans("<4I")
        return {
            "sys_mhz": hz / 1e6,
            "write_MBs": 393216 / w,
            "read_MBs": 393216 / r,
            "errors": bad,
        }  # wipes the monitor

    def bootloader(c):
        c.s.write(b"B")
        c.s.close()
