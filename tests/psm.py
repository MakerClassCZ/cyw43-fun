"""Checks the PSM: python tests/psm.py              only the assembler, no board
                  python tests/psm.py PORT         and cyw_psm.h on a board that runs examples/monitor
The second one needs python tools/chip_build.py --out build --radio PICO_SDK_PATH --psm tests/sum.psm --psm tests/deaf.psm tests/psm.c"""

import os, random, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "../tools"), os.path.join(HERE, "../python")]
from psm import Assembler, Error, disassemble, make_header

bad = 0


def ok(name, good, *info):
    global bad
    bad += not good
    print("ok  " if good else "FAIL", name, *info, flush=True)


def asm(text):
    return Assembler().assemble(text)


def assembler():
    def enc(c, x, y, z):
        return c << 39 | x << 26 | y << 13 | z

    good = [  # worked out by hand from the public description
        ("add r1, 1, r2", enc(0x1C0, 0x1781, 0x1801, 0x1782)),
        ("subc. [0x10], spr119, [3,off2]", enc(0x1D3, 0x010, 0x1119, 0x1503)),
        ("or r63, 0xFFFF, r0", enc(0x160, 0x17BF, 0x1FFF, 0x1780)),
        ("mov 1023, r0", enc(0x160, 0x1BFF, 0x1800, 0x1780)),
        ("mov 0x1234, r5", enc(0x378, 0x1812, 0x1834, 0x1785)),
        ("mov 1024, r5", enc(0x378, 0x1804, 0x1800, 0x1785)),
        ("mov REPORT, [7]", enc(0x160, 0x1062, 0x1800, 0x007)),
        ("jmp 0x1234", enc(0x77F, 0x1780, 0x1780, 0x1234)),
        ("jnext 0xB6, 5", enc(0x6B6, 0x1780, 0x1780, 5)),
        ("orx 7, 8, 1, 2, r0", enc(0x378, 0x1801, 0x1802, 0x1780)),
        ("jl r1, r2, 3", enc(0x0DA, 0x1781, 0x1782, 3)),
        ("jls r1, r2, 3", enc(0x0D2, 0x1781, 0x1782, 3)),
        ("jand r1, r2, 3", enc(0x041, 0x1781, 0x1782, 3)),
        ("jnand r1, r2, 3", enc(0x040, 0x1781, 0x1782, 3)),
        ("ret", enc(5, 0x1780, 0x1780, 0)),
        ("nap", enc(1, 0, 0, 0)),
        ("A = 3\nB = A * 4 + 1\nx = [B]\ny = x\nadd y, B - 1, x ; c", enc(0x1C0, 13, 0x180C, 13)),
        ("SAMPLE = r1\nadd SAMPLE, 1, r2", enc(0x1C0, 0x1781, 0x1801, 0x1782)),
    ]
    ok("instructions", all(asm(t) == [w] for t, w in good), len(good))
    ok(
        ".rest",
        asm("a: nap\n.rest a")
        == asm("nap\nw: je spr063, 0, 0\njne spr063, 1, w\nmov 2, spr063\njmp w"),
    )
    wrong = """add [1], [2], r0|add spr1, spr2, r0|add r64, 0, r0|add 1024, r0, r0|add r0, r0, 5|jmp nowhere
a: nap\\na: nap|r1 = 5|add = 5|add r0, r1|jump r0|mov 0x10000, r0|mov nothing, r0|[1|add [0x1000], 0, r0
add [0x80,off0], 0, r0|add [0,off7], 0, r0|srx 16, 0, r0, r1, r2|jmp 0x2000|x = y|x = 1 / 0|x = 1 << -1
add r0, 1.5, r0|add , r0, r1|.rest nowhere|SAMPLE = r1\\nSAMPLE = r2"""
    missed = []
    texts = [t.replace("\\n", "\n") for t in wrong.replace("\n", "|").split("|")]
    for t in texts:
        try:
            asm(t)
            missed.append(t)
        except Error:
            pass
    ok("mistakes are found", not missed, len(texts), missed)
    code = asm(open(os.path.join(HERE, "sum.psm")).read())
    ok("back to text and again", asm(disassemble(code)) == code)
    with tempfile.TemporaryDirectory() as t:
        p, h = os.path.join(t, "many.py"), os.path.join(t, "many.psm.h")
        open(p, "w").write(
            "print('PLACE = [5]')\nfor i in range(3): print(f'    mov {i}, PLACE')\n"
        )
        n = make_header(p, h)
        text = open(h).read()
        ok(
            "a program that Python writes",
            n == 3 and "many_psm[6]" in text and "many_PLACE = 5" in text,
        )


def board(port):
    from cyw import Chip

    c = Chip(port)
    c.s.timeout = 10
    for mhz in (96, 160):
        c.up(mhz)
        p = c.load(os.path.join(HERE, "../build/psm.bin"))
        print("%d MHz" % mhz)
        ok("not before the radio", p.load(0) == -17 and p.report() == 0)
        ok("pause without a program", p.pause() < 1000000)
        ok("radio", p.radio() == 0)
        ok("too big", p.load(2) == -9)
        ok("load", p.load(0) == 0)
        zero = bytes(8192)
        for at, n in (
            (0, 4096),
            (1, 4095),
            (7, 1),
            (8, 1),
            (9, 0),
            (101, 2),
            (101, 3),
            (100, 5),
            (4095, 1),
        ):
            d = os.urandom(8192)
            p.write("table", d)
            p.load(0)  # clears it
            p.get_many(0, 4096)
            clear = p.read("back") == zero
            p.put_many(at, n)
            p.get_many(0, 4096)
            good = p.read("back") == zero[: 2 * at] + d[: 2 * n] + zero[2 * (at + n) :]
            p.write("back", zero)
            p.get_many(at, n)
            good &= p.read("back") == d[: 2 * n] + zero[2 * n :]
            if not (clear and good):
                ok("shared memory, %d words from %d" % (n, at), False, clear, good)
                break
        else:
            ok("shared memory, all lengths and places", True)
        p.put(33, 0x1234)
        p.put(32, 0xABCD)
        ok("single words", (p.get(32), p.get(33)) == (0xABCD, 0x1234))
        p.load(0)
        p.go()
        e = 0
        for i in range(100):
            v = [random.randrange(65536) for _ in range(random.randrange(1, 100))]
            x = random.randrange(65536)
            p.write("table", struct.pack("<%dH" % len(v), *v))
            e += p.sum(len(v), x) != (sum(v) + x) % 65536
        ok("it adds up", e == 0 and p.report() == 100, e, p.report())
        t = [p.pause() for _ in range(3)]
        p.write("table", bytes(2))
        ok("it rests, asked again too", max(t) < 100 and p.sum(1, 5) == -1, t, "us")
        p.resume()
        ok("and goes on with what waited", p.sum(1, 5) == 5)
        ok("20000 times pause and resume", p.often(20000, False, timeout=20) == 0)
        ok("still works", p.sum(1, 7) == 7)
        ok("10000 times stop and start", p.often(10000, True, timeout=20) == 0)
        ok("still works", p.sum(1, 9) == 9)
        e = [p.radio() for _ in range(20) if p.go() is None]
        ok("cyw_radio_start() while it reads", not any(e), p.load(0), p.go(), p.sum(1, 3))
        p.load(1)
        p.go()
        t = p.pause()
        ok("one that never rests", t >= 1000000 and p.report() == 7, t - 1000000, "us")
        p.stop()
        ok("and the next one", p.load(0) == 0 and p.go() is None and p.sum(1, 4) == 4)
    c.s.close()


assembler()
if len(sys.argv) > 1:
    board(sys.argv[1])
sys.exit(bad > 0)
