"""The PSM program of radio.c: prints it. It splits what a receiver tuned to the middle between two
channels hears into both of them, all the time.

Samples come at 20 MS/s. A block has 160 of them: 32 half chips, 8 us, 1280 cycles. This takes about
1070, so it needs 160 MHz. A half chip has 5 samples, 4 of them are used: a = x0 - x2, b = x1 - x3.
Then a + jb is what lies 5 MHz below the middle, a - jb what lies 5 MHz above, and the zero of the
receiver drops out. A value is this group and the one before, turned by a quarter: 8 of 9 samples.

The memory of the samples is shared by three. All numbers are words of 32 bits, I in the lower half:
  0       the ring of samples; radio.c sets its end
  SIGNS   64 blocks * 4: lower channel in phase 0 and 1, upper channel in phase 0 and 1. The signs
          of 16 chips, 1 = negative, the first one in bit 15
  VALUES  4 rings of 1024 values, in the same order, a value for each chip
Both channels keep turning by half a turn from chip to chip, radio.c knows that. REPORT counts the
blocks."""

RING, SIGNS, VALUES = 3840, 3840, 4096  # the ring ends where the signs begin

SETUP = f"""
RING = {RING}
SIGNS = {SIGNS}
VALUES = {VALUES}
place = r20         ; the next block in the ring
buffer = r21        ; it goes to this word of shared memory, 0x200 or 0x400
SIGN = r22          ; the sign of a sample: I and Q have 13 bits
count = r23
first = r26         ; 1 = no block is copied yet
RING_SIZE = r27
OTHER = r34
ring0 = r30         ; where the values of this block go
ring1 = r31
ring2 = r32
ring3 = r33

    mov RING, RING_SIZE
    mov 0x600, OTHER
    mov 0x1000, SIGN
    mov 0, place
    mov 0x200, buffer
    mov 0, count
    mov 1, first
    mov 0, r10
    mov 0, r11
    mov 0, r12
    mov 0, r13
    mov 0, COPY_ON
    jmp wait
rest:
    .rest wait
wait:
    jne ASK, 0, rest
    sub NEWEST, place, r1
    jges r1, 0, positive
    add r1, RING_SIZE, r1
positive:
    jl r1, 168, wait
copy:                           ; the next block, while the one before is worked on
    jext 0x2F, copy
    mov 0, COPY_ON
    mov place, COPY_FROM
    sl buffer, 1, COPY_TO
    mov 640, COPY_BYTES
    mov 0x805, COPY_ON
    add place, 160, place
    jne place, RING_SIZE, inside
    mov 0, place
inside:
    xor buffer, OTHER, buffer
    je first, 1, begin
    and count, 63, r1
    sl r1, 6, r1                ; 16 values of 4 bytes
    mov 4 * VALUES, ring0
    add ring0, r1, ring0
    mov 0x1000, r2
    add ring0, r2, ring1
    add ring1, r2, ring2
    add ring2, r2, ring3
    mov buffer, spr060
"""

END = """
    add count, 1, count
last:
    jnzx 0, 0, SAMPLE, 0, last  ; the last word is written
    mov count, REPORT
    jmp wait
begin:
    mov 0, first
copying:
    jnext 0x2F, copying
    jmp wait
"""


def nothing(cycles):
    return "    or r0, 0, r0\n" * cycles


def split():
    # Two words written right after each other lose the first one while the copy runs, for up to
    # about 8 cycles. So the upper channel is written in the middle of the next half chip
    text, base, late = "", 0, ""
    old, new = ("r10", "r11", "r12", "r13"), ("r14", "r15", "r16", "r17")
    for h in range(32):
        at = 10 * h - base  # 2 words a sample
        if at + 7 > 63:  # that is as far as [n,off0] reaches
            text += f"    add spr060, {at}, spr060\n" + nothing(3)
            base, at = base + at, 0
        difference = [
            f"""    xor [{at + k},off0], SIGN, r7
    xor [{at + k + 4},off0], SIGN, r8
    sub r7, r8, {to}
"""
            for k, to in enumerate(("r3", "r4", "r5", "r6"))  # I and Q of a, I and Q of b
        ]
        low_i, low_q, up_i, up_q = old  # of the group before
        i, q, u, v = new
        phase, byte = h & 1, 4 * (h // 2)
        signs = 40 + 2 * phase  # r40 to r43 lower channel, r44 to r47 upper channel
        text += "".join(difference[:2]) + late + "".join(difference[2:])
        text += f"""    sub r3, r6, {i}
    add r4, r5, {q}
    add r3, r6, {u}
    sub r4, r5, {v}
    add ring{phase}, {byte}, SAMPLE
    add {i}, {low_q}, r28
    sub {q}, {low_i}, r29
    mov r28, SAMPLE_LOW
    mov r29, SAMPLE_HIGH
    srx 15, 15, r28, r{signs}, r{signs}
    srx 15, 15, r29, r{signs + 1}, r{signs + 1}
    sub {u}, {up_q}, r18
    add {v}, {up_i}, r19
    srx 15, 15, r18, r{signs + 4}, r{signs + 4}
    srx 15, 15, r19, r{signs + 5}, r{signs + 5}
"""
        late = f"""    add ring{phase + 2}, {byte}, SAMPLE
    mov r18, SAMPLE_LOW
    mov r19, SAMPLE_HIGH
"""
        old, new = new, old
    text += nothing(6) + late
    text += """    and count, 63, r1
    sl r1, 4, r1
    mov 4 * SIGNS, r2
    or r1, r2, r1
"""
    for k in range(4):
        text += nothing(4)
        text += f"""    add r1, {4 * k}, SAMPLE
    mov r{40 + 2 * k}, SAMPLE_LOW
    mov r{41 + 2 * k}, SAMPLE_HIGH
"""
    return text


if __name__ == "__main__":
    print(SETUP + split() + END)
