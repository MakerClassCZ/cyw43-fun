# The PSM, the controller inside the MAC

The MAC of the CYW43439 has a processor of its own, the PSM. In normal life it runs the microcode of the Wi-Fi firmware. After `cyw_radio_start()` it is free, and `cyw_psm.h` runs your program there.

- 16 bits, 64 registers, one instruction a cycle, the same clock as the Wi-Fi CPU (96 MHz, or what `cyw_wifi_set_mhz()` set).
- It reads the samples of the radio in 7 to 9 cycles each from any place, or copies them in blocks at one cycle each. The Wi-Fi CPU needs 15 to 30.
- It has no RAM of its own besides 4096 words of shared memory, no interrupts for you and no debugger.

It pays off where much is read and little comes out: watch for a signal, add samples up, do something at an exact moment. It does not pay off for work that hands all of its data over, because the CPU reads shared memory as slowly as it reads samples.

Everything here was measured on a PicoPad (Pico W module) at 96 and 160 MHz, unless it says otherwise. The instruction set comes from the public description at [bcm-v4.sipsolutions.net](https://bcm-v4.sipsolutions.net/802.11/Microcode/). There is no microcode of the vendor in this library.

## A program

`count.psm`:

```
LIMIT = [0]                     ; a name for word 0 of shared memory
    mov 0, r1
again:
    jne ASK, 0, rest            ; the other side wants us to rest
    add r1, 1, r1
    jne r1, LIMIT, again
    add REPORT, 1, REPORT       ; tell the other side
    mov 0, r1
    jmp again
rest:
    .rest again                 ; rests, then goes on at `again`
```

```cmake
cyw_add_program(chip SOURCES chip.c RADIO PSM count.psm)
```
```c
#include "cyw_psm.h"
#include "count.psm.h"                          // count_psm[] and count_LIMIT

cyw_radio_start();
cyw_psm_load(count_psm, sizeof count_psm);
cyw_psm_put(count_LIMIT, 1000);
cyw_psm_start();
...
if (cyw_psm_report() != was) ...
```

`examples/psm` is a complete one. If `PSM` gets a file that ends with `.py`, the build runs it, and what it prints is the program. That is the way to repeat pieces and to count cycles, there are no macros. `examples/ieee802154/mac.py` does both: it looks for the start of frames in the ring of samples, and sends frames at a time to the cycle.

## Resting

**A program that is stopped while it reads samples can hang the bus of the MAC**, and then only `cyw_up()` helps. A test with 10000 stops at any moment hung all three times it was tried; with the rest in between 10000 went well, at 96 and at 160 MHz.

So `cyw_psm_stop()` and `cyw_psm_pause()` set `ASK` and wait until the program rests. For that it has to look at `ASK` at least every 0.5 ms, at a place where no sample is on its way, and jump to a `.rest`. A program without it still runs, but `cyw_psm_pause()` returns false after 1 ms, and `cyw_psm_stop()` stops it wherever it is.

Pause it also before you transmit or start the capture again. When it goes on, `NEWEST` may be anywhere, so begin with what is new.

## The language

One instruction a line, the result goes to the last operand. `;` and `//` start a comment, `name:` is a place to jump to, `name = value` gives a name to a number, a register or a word of shared memory. Numbers can be expressions: `4 * SIZE + 1`.

| operand | |
|---|---|
| `r0` to `r63` | registers |
| `[5]` | word 5 of shared memory, 0 to 4095 |
| `[5,off0]` | the word 5 after the one that `spr060` points to; `off1` goes with `spr061`, up to `off6` |
| `spr0AB` | a register of the MAC, 000 to 3FF, hexadecimal. The CPU sees 000 to 1FF at `MAC_BASE + 0x400 + 2 * number` |
| -1024 to 1023 | a number in any instruction; `mov` takes every 16-bit number |

Of the two inputs only one can be shared memory, and only one a MAC register. The assembler says so.

| instruction | |
|---|---|
| `mov a, d` | |
| `add` `sub` `and` `or` `xor` `nand a, b, d` | `nand` is `a & ~b`. `add.` and `sub.` set the carry, `addc` and `subc` use it |
| `sl` `sr` `sra` `rl` `rr a, b, d` | shift, shift with the sign, rotate, by b |
| `mul a, b, d` | without a sign; the upper half goes to d, the lower one to `spr06D` |
| `srx m, s, a, b, d` | m + 1 bits from bit s on of the 32 bits b:a |
| `orx m, s, a, b, d` | a rotated left by s; its m + 1 bits from bit s on, and all other bits from b |
| `je` `jne a, b, L` | jump if equal, not equal |
| `jl` `jle` `jg` `jge a, b, L` | less and so on, without a sign; `jls` `jles` `jgs` `jges` with a sign |
| `jand` `jnand a, b, L` | `a & b` is not 0, is 0 |
| `jzx` `jnzx m, s, a, b, L` | those bits, as in `srx`, are all 0, are not |
| `jext` `jnext c, L` | a condition of the hardware is true, false; 0x2F: the copy below still runs |
| `jmp L`, `call L`, `ret` | |
| `.rest L` | see above |

## How long it takes

| | cycles |
|---|---|
| most instructions, also with shared memory or a MAC register | 1 |
| read and write shared memory in one instruction | 2 |
| `mul` | 4 |
| a conditional jump that jumps / does not | 3 / 1 |
| using `[n,off0]` right after a new value for `spr060` | 3 more |
| each access of the CPU to a MAC register meanwhile | about 1 |

The last line matters if your program counts cycles: let the CPU stay away from the MAC and from `cyw_psm_...()` for that time.

## The hardware around it

These names are there already.

**One sample.** Write the address, wait 4 cycles (any other work), read. Without the wait the data are wrong.

```
    orx 13, 2, r1, 2, SAMPLE    ; r1 = place in the ring; 4 * place | 2
    ...                         ; 4 instructions
    mov SAMPLE_LOW, r2          ; bits 15:0
    mov SAMPLE_HIGH, r3         ; bits 31:16
```

`NEWEST` is the place that was written last. What the bits mean is in [cyw_radio.h](../chip/cyw_radio.h); the numbers have 13 bits, `sl v, 3` puts the sign into bit 15. To write a word, set `SAMPLE` to 4 * place, then `SAMPLE_LOW`, then `SAMPLE_HIGH`, which starts it.

**A block of samples into shared memory**, 256 bytes in 78 cycles, while the program does something else:

```
    mov 0, COPY_ON
    mov 0x400, COPY_TO          ; bytes, so word 0x200. Set it every time, it moves on
    mov r1, COPY_FROM           ; place in the ring
    mov 256, COPY_BYTES
    mov 0x805, COPY_ON
busy:
    jext 0x2F, busy             ; from a few cycles after the start until it is done
```

While it runs nobody else may write to shared memory, and the CPU must not read it: the copy then loses a word.

**The player.** `PLAY_START` and `PLAY_END` are what `cyw_radio_play_next()` writes.

**Registers of the PHY**, about 10 cycles. The CPU must not use the PHY at the same time.

```
    mov 3, PHY_DATA             ; value first
    mov 0x4547, PHY             ; 0x4000 + register: write 3 to 0x547. 0x6000 + register: read into PHY_DATA
busy:
    jnzx 0, 14, PHY, 0, busy    ; bit 14: it still works
```
