"""The PC side of the Bluetooth tests; needs Bluetooth in the PC. bt.py PORT example|echo   with examples/bluetooth or tests/bt_echo on the board"""

import asyncio, os, re, socket, sys, threading, time
import serial

bad = 0


def ok(name, good, *info):
    global bad
    bad += not good
    print("%-7s %s" % ("ok" if good else "FAILED", name), *info, flush=True)


def log(s, sec, want=None):  # lines the board prints
    t = time.time()
    o = []
    while time.time() - t < sec:
        l = s.readline().decode(errors="replace").strip()
        if l:
            o.append(l)
        if want and re.search(want, l):
            return l
    return None if want else o


def rf(
    addr, wait=15, tries=3, secure=False
):  # the first call after a reset of the board may still meet the old link of the PC
    for i in range(tries - 1):
        try:
            return rf(addr, wait, 1, secure)
        except OSError as e:
            print("        not connected:", e)
            time.sleep(2)
    k = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
    k.settimeout(wait)
    if secure:
        k.setsockopt(3, -0x7FFFFFFF, 1)
        k.setsockopt(
            3, 2, 1
        )  # SO_BTH_AUTHENTICATE, SO_BTH_ENCRYPT: BTstack refuses anything less by default
    k.connect((addr, 1))
    return k


class Pc:  # pairing on Windows without its dialog. Windows forgets it with the link, so the answers go on until remove()
    def __init__(p, addr):
        import ctypes as C
        from ctypes import wintypes as W

        class Info(C.Structure):
            _fields_ = [
                ("size", W.DWORD),
                ("addr", C.c_ulonglong),
                ("cls", W.ULONG),
                ("flags", W.BOOL * 3),
                ("t", W.WORD * 16),
                ("name", W.WCHAR * 248),
            ]

        class Ask(C.Structure):
            _fields_ = [
                ("info", Info),
                ("method", C.c_int),
                ("io", C.c_int),
                ("req", C.c_int),
                ("number", W.ULONG),
            ]

        class Answer(C.Structure):
            _fields_ = [
                ("addr", C.c_ulonglong),
                ("method", C.c_int),
                ("u", C.c_ubyte * 32),
                ("negative", C.c_ubyte),
            ]

        p.C, p.lib = C, C.WinDLL("bthprops.cpl")
        p.info = Info(C.sizeof(Info), int(addr.replace(":", ""), 16))
        p.asked = None

        def cb(_, q):
            q = q.contents
            p.asked = q.method
            r = Answer(q.info.addr, q.method)
            C.memmove(r.u, C.byref(C.c_ulong(q.number)), 4)
            p.lib.BluetoothSendAuthenticationResponseEx(None, C.byref(r))
            return True

        p.cb = C.WINFUNCTYPE(W.BOOL, C.c_void_p, C.POINTER(Ask))(cb)

    def pair(p):
        p.h = p.C.c_void_p()
        p.lib.BluetoothRegisterForAuthenticationEx(p.C.byref(p.info), p.C.byref(p.h), p.cb, None)
        return p.lib.BluetoothAuthenticateDeviceEx(None, None, p.C.byref(p.info), None, 0)

    def remove(p):
        p.lib.BluetoothUnregisterAuthentication(p.h)
        return p.lib.BluetoothRemoveDevice(p.C.byref(p.C.c_ulonglong(p.info.addr)))


def example(s, addr):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    U = "43790002-5d4b-4c59-a1b0-0c7943439000"
    pc = Pc(addr)
    signed = lambda d: [v - 256 if v > 127 else v for v in d]

    async def le(tries=3):  # the example borrows the antenna for Wi-Fi, so not every try succeeds
        for i in range(tries - 1):
            try:
                return await le_once()
            except (BleakError, TimeoutError) as e:
                print("        LE not connected:", e)
                await asyncio.sleep(2)
        await le_once()

    async def le_once():
        d = await BleakScanner.find_device_by_filter(
            lambda d, a: d.address.upper() == addr.upper(), timeout=15
        )
        ok("LE: seen", d is not None, d)
        if not d:
            return
        async with BleakClient(d, winrt={"use_cached_services": False}) as c:
            v = signed(await c.read_gatt_char(U))
            ok("LE: read", len(v) == 13 and any(x != v[0] for x in v), v)
            n = []
            await c.start_notify(U, lambda _, x: n.append(signed(x)))
            await asyncio.sleep(6)
            ok("LE: one notification a second", 5 <= len(n) <= 7, len(n))

    t = time.time()
    e = pc.pair()
    ok("classic: paired", e == 0, "error %d, method %s, %.1f s" % (e, pc.asked, time.time() - t))
    try:
        k = rf(addr, secure=True)
        f = k.makefile("rb")
        f.readline()
        t = time.time()
        v = [f.readline().split() for _ in range(5)]
        ok(
            "classic: one line a second",
            all(len(x) == 13 for x in v) and 4 < time.time() - t < 6.5,
            b" ".join(v[-1]).decode(),
        )
        asyncio.run(le())
        f.readline()
        ok("classic: still open after LE", len(f.readline().split()) == 13)
        k.close()
    finally:
        pc.remove()


def echo(s, addr, size=300000):
    for turn in range(2):
        t = time.time()
        k = rf(addr)
        t1 = time.time()
        d = os.urandom(size)
        got = bytearray()
        threading.Thread(target=k.sendall, args=(d,), daemon=True).start()
        while len(got) < size:
            x = k.recv(4096)
            if not x:
                break
            got += x
        t2 = time.time()
        k.close()
        ok(
            "echo of %d bytes" % size,
            bytes(got) == d,
            "connected in %.1f s, %.0f KB/s each way" % (t1 - t, size / (t2 - t1) / 1000),
        )
        time.sleep(1)
    s.reset_input_buffer()
    l = log(s, 4, r"echo \d+")
    m = re.findall(r"\d+", (l or "").partition("echo")[2])
    ok("the Wi-Fi CPU worked all the time", m and int(m[1]) > 10 and m[2] == "0", l)


if __name__ == "__main__":
    s = (
        None if sys.argv[1] == "-" else serial.Serial(sys.argv[1], 115200, timeout=1)
    )  # "-" with the address as third argument: without the port
    if s:
        s.dtr = True
    addr = sys.argv[3] if len(sys.argv) > 3 else None
    if not addr:
        l = log(s, 6, r"^(?!00:00)[0-9A-F]{2}(:[0-9A-F]{2}){5}")
        addr = l and l[:17]
    if not addr:
        print(log(s, 3))
        sys.exit("no address; give it as the third argument")
    print("board", addr)
    globals()[sys.argv[2]](s, addr)
    print("ALL OK" if not bad else "%d FAILED" % bad)
    sys.exit(bad > 0)
