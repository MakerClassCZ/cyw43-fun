"""The PSM program of radio.c built with CYW_154_PSM: prints it. It does one of two things.

It watches for the preamble of a frame all the time, in every second half chip of the ring at
40 MS/s. Only signs are used. Turn from chip to chip: v1 = sign(I before) ^ sign(Q now) ^ 1,
v2 = sign(I now) ^ sign(Q before), 1 = forwards. The same is done with I + Q and Q - I, because a
carrier that stands still near an axis gives wrong signs even to a strong signal. The preamble is
the same symbol 8 times: each turn is the majority of 3 symbols. They are compared with the 32
rotations of symbol 0, 128 comparisons, every 32 us, in the phase whose last symbols are more alike.
A block has 32 samples, 10 apart: 16 chips in two phases, 8 us, 1280 cycles. It takes about 850 at
most, so this needs 160 MHz.

Or it sends a frame from the 8 pieces of 1 us in the ring, at a time to the cycle. The CPU has
called cyw_radio_play_on() for the first piece while the program rested, and puts the order into
ORDER and DELAY before cyw_psm_resume(). ORDER is 0 again when the frame is out. Then the program
waits until the CPU has asked it to rest and has started the capture again."""

US = 160  # cycles

SETUP = """
ZERO_I = [0]        ; zero of the receiver * 8
ZERO_Q = [1]
LIMIT_32 = [2]      ; most errors after 32 comparisons
LIMIT_128 = [3]     ; and after all
SYMBOL = [4]        ; signs of symbol 0, low and high half, newest chip in bit 0
WATCH = [6]         ; 0 = only send
ORDER = [7]         ; symbols to send
PLACE = [8]         ; the sample where the block with the preamble ended. REPORT counts them
DELAY = [9]         ; before sending, in steps of 4 cycles, 1 at least
ROWS = [0x80]       ; 17 rows of 16: first sample of each piece of a symbol after a chip 0; the end
NAMES = [0x200]     ; the symbols to send: address of their row; row 16 after the last one
; 0x20 to 0x26 how alike the last blocks were, 0x30 to 0x5F the turns of the last 6 blocks

M5 = r30
M3 = r31
MF = r32
RING_BYTES = r33
ALL = r34
RING = r35
LATE = r59
found = r10
at = r1
t = r2
x = r3
y = r4
zero_i = r5
zero_q = r6
place = r7
hold = r8
behind = r9
k = r40
lo = r41
hi = r42
best = r43
which = r44
h1 = r45
h2 = r46
p1 = r54
p2 = r55
alike = r57

cur = r1
next = r2
left = r3
delay = r4
symbol = r5

    mov 0x5555, M5
    mov 0x3333, M3
    mov 0x0F0F, MF
    mov 0x7FFF, RING_BYTES
    mov 0x1FFF, RING
    mov 5000, LATE
    mov 0xFFFF, ALL
    mov 0, found
begin:
    mov ORDER, left
    jne left, 0, send
    mov WATCH, t
    jne t, 0, again
idle:
    .rest begin
"""


def ones(a, b, d):
    """The number of ones in a and b -> d, 22 cycles; r50 to r52 are lost"""
    s = ""
    for v, o in ((a, "r50"), (b, "r51")):
        s += f"""
    srx 14, 1, {v}, 0, r52
    and r52, M5, r52
    sub {v}, r52, {o}
    srx 13, 2, {o}, 0, r52
    and r52, M3, r52
    and {o}, M3, {o}
    add {o}, r52, {o}"""
    return f"""{s}
    add r50, r51, r50
    srx 11, 4, r50, 0, r52
    and r52, MF, r52
    and r50, MF, r50
    add r50, r52, r50
    srx 7, 8, r50, 0, r52
    and r50, 0xFF, r50
    add r50, r52, {d}
"""


# Registers of each phase: the signs of this block and of the one before, and how alike they were
PHASES = [
    dict(zip(("I", "Q", "A", "B", "I_old", "Q_old", "A_old", "B_old", "sum"), regs))
    for regs in ([f"r{n}" for n in range(12, 21)], [f"r{n}" for n in range(21, 30)])
]


def take_block():
    """32 samples -> their signs"""
    s = """
again:
    mov 5, hold                 ; 6 blocks before the first comparison
    and NEWEST, RING, place
    orx 13, 2, place, 2, at
    mov 300, [0x20]
    mov 300, [0x21]
    mov 300, [0x22]
    mov 300, [0x24]
    mov 300, [0x25]
    mov 300, [0x26]
block:
    jne ASK, 0, idle            ; never rests while it reads samples
    sub NEWEST, place, behind
    and behind, RING, behind
    jl behind, 330, block
    jg behind, LATE, again      ; the ring has begun anew
    mov ZERO_I, zero_i
    mov ZERO_Q, zero_q
    mov at, SAMPLE
    add at, 40, at
    and at, RING_BYTES, at
    or r0, 0, r0
    or r0, 0, r0
"""
    for i in range(32):
        p = PHASES[i & 1]
        s += f"""
    mov SAMPLE_LOW, t
    srx 15, 10, t, SAMPLE_HIGH, y
    mov at, SAMPLE
    add at, 40, at
    and at, RING_BYTES, at
    sl t, 3, x
    sub x, zero_i, x
    srx 15, 15, x, {p["I"]}, {p["I"]}
    sub y, zero_q, y
    srx 15, 15, y, {p["Q"]}, {p["Q"]}
    sra x, 1, x
    sra y, 1, y
    add x, y, t
    srx 15, 15, t, {p["A"]}, {p["A"]}
    sub y, x, t
    srx 15, 15, t, {p["B"]}, {p["B"]}
"""
    return f"""{s}
    sub at, 40, at
    and at, RING_BYTES, at
    add place, 320, place
    and place, RING, place
"""


def turns_of_block():
    """The signs -> the turns, and how alike they are to those of the symbol before"""
    s = ""
    for j, p in enumerate(PHASES):
        for z, (i, q) in enumerate((("I", "Q"), ("A", "B"))):
            h = 0x30 + 24 * j + 12 * z
            s += f"""
    srx 15, 1, {p[i]}, {p[i + "_old"]}, r50
    xor r50, {p[q]}, r50
    xor r50, ALL, h1            ; v1
    srx 15, 1, {p[q]}, {p[q + "_old"]}, r51
    xor r51, {p[i]}, h2         ; v2
    mov {p[i]}, {p[i + "_old"]}
    mov {p[q]}, {p[q + "_old"]}
    xor h1, [{h + 1}], p1
    xor h2, [{h + 7}], p2
{ones("p1", "p2", "r49" if z else "alike")}"""
            if z:
                s += "    add alike, r49, alike\n"
            for g, v in ((h, "h1"), (h + 6, "h2")):
                for n in range(5, 0, -1):
                    s += f"    mov [{g + n - 1}], [{g + n}]\n"
                s += f"    mov {v}, [{g}]\n"
        m = 0x20 + 4 * j
        s += f"""
    add [{m}], alike, r50
    add [{m + 1}], r50, r50
    add [{m + 2}], r50, {p["sum"]}
    mov [{m + 1}], r50
    mov r50, [{m + 2}]
    mov [{m}], r50
    mov r50, [{m + 1}]
    mov alike, [{m}]
"""
    return s


def compare(every=4):
    """The better phase with all rotations of symbol 0, every so many blocks"""
    s = f"""
    je hold, 0, ready
    sub hold, 1, hold
    jmp block
ready:
    mov {every - 1}, hold
    mov 0x30, r50
    jle {PHASES[0]["sum"]}, {PHASES[1]["sum"]}, chosen
    mov 0x48, r50
chosen:
    mov r50, spr060
    mov SYMBOL, lo
    mov [5], hi
    mov LIMIT_128, best
    add best, 1, best
    mov 99, which
    mov 0, k
"""
    # Majority of this symbol and the two before: the newer half of the 4 signs, the older half
    turn = [f"r{n}" for n in (36, 37, 38, 39, 45, 46, 47, 58)]
    for z, d in enumerate(turn):
        g = 6 * (z & 3) + (z >> 2)
        s += f"""
    mov [{g},off0], r50
    mov [{g + 2},off0], r51
    and r50, r51, r52
    or r50, r51, r50
    and r50, [{g + 4},off0], r50
    or r50, r52, {d}
"""

    def errors(a, b, half, d):
        return f"""
    xor {turn[a]}, {half}, p1
    xor {turn[b]}, {half}, p2
{ones("p1", "p2", d)}"""

    return f"""{s}
turn:
{errors(0, 2, "lo", "r49")}
    jg r49, LIMIT_32, worse
{errors(5, 7, "hi", "r48")}
    add r49, r48, r49
    jge r49, best, worse
{errors(1, 3, "lo", "r48")}
    add r49, r48, r49
{errors(4, 6, "hi", "r48")}
    add r49, r48, r49
    jge r49, best, worse
    mov r49, best
    mov k, which
worse:
    srx 15, 1, lo, hi, r50
    srx 15, 1, hi, lo, hi
    mov r50, lo
    add k, 1, k
    jne k, 32, turn
    je which, 99, block
    mov place, PLACE
    add found, 1, found
    mov found, REPORT
    jmp block
"""


def wait(n, name):
    """Exactly n cycles. A jump on a condition takes 3 when it is taken, else 1"""
    if n < 0:
        raise SystemExit(f"{name} is {-n} cycles too long")
    s = ""
    if n >= 3:
        rounds = (n + 1) // 4
        s = f"""
    mov {rounds}, r9
{name}:
    sub r9, 1, r9
    jne r9, 0, {name}
"""
        n -= 4 * rounds - 1
    return s + "    or r9, 0, r9\n" * n


def send():
    s = f"""
send:
    mov DELAY, delay
    mov 0x200, spr061           ; NAMES
    mov 0x547, symbol
    mov 3, PHY_DATA             ; ready for the write below
    mov [0,off1], spr060
    orx 1, 13, 2, symbol, r6
    mov [0,off0], cur
    add cur, 40, cur            ; as after a chip 1
later:
    sub delay, 1, delay
    jne delay, 0, later
    mov r6, PHY                 ; on air
{wait(US // 4 - 1, "lead")}
symbols:
"""
    for n in range(15):
        s += f"""
    add cur, 39, PLAY_END
    mov [{n + 1},off0], next
    mov next, PLAY_START
    mov next, cur
{wait(US - 4, f"piece{n}")}"""
    # 15 instructions, 3 cycles of waiting after a new base register, and the jump back
    return f"""{s}
    add cur, 39, PLAY_END
    add spr061, 1, spr061
    mov [0,off1], spr060
    mov [0,off0], next
    jl cur, 160, low            ; the last odd chip was 0
    add next, 40, next
    jmp both
low:
both:
    mov next, PLAY_START
    sub left, 1, left
    mov next, cur
{wait(US - 19, "piece15")}
    jne left, 0, symbols
{wait(US // 4 - 2, "tail")}
    mov 2, PHY_DATA
    orx 1, 13, 2, symbol, PHY   ; off
    mov 0, ORDER
sent:
    je ASK, 0, sent             ; the capture does not run yet
    jmp idle
"""


if __name__ == "__main__":
    print(SETUP + take_block() + turns_of_block() + compare() + send())
