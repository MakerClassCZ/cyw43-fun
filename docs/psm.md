# PSM, the MAC controller

The PSM is a small processor inside the Wi-Fi MAC of the CYW43439. It normally runs the microcode of the Wi-Fi firmware. After `cyw_radio_start()` it is idle, and `cyw_psm.h` can load and run your program on it.

- 16-bit, 64 registers, one instruction per cycle, same clock as the Wi-Fi CPU (96 MHz, or what `cyw_wifi_set_mhz()` set).
- Reading a radio sample takes 7 to 9 cycles at a random address, or about one cycle per sample with a block copy. The Wi-Fi CPU needs 15 to 30 cycles.
- Its only data memory is 4096 words shared with the CPU. Interrupts are not available to your program, and there is no debugger.

It suits tasks that read many samples and produce little output, such as signal detection and accumulation, and tasks that need exact timing. It does not help when all data must be passed to the CPU, because the CPU reads shared memory as slowly as samples.

Unless noted otherwise, everything here was measured on a PicoPad (Pico W module) at 96 and 160 MHz. The instruction set is based on the public documentation at [bcm-v4.sipsolutions.net](https://bcm-v4.sipsolutions.net/802.11/Microcode/). This library contains no vendor microcode.

## A program

`count.psm`:

```
LIMIT = [0]                     ; names word 0 of shared memory
    mov 0, r1
again:
    jne ASK, 0, rest            ; the CPU requests a pause
    add r1, 1, r1
    jne r1, LIMIT, again
    add REPORT, 1, REPORT       ; notify the CPU
    mov 0, r1
    jmp again
rest:
    .rest again                 ; pauses, then continues at `again`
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

`examples/psm` is a complete example. The assembler has no macros. To generate repeated code or count cycles, pass a `.py` file to `PSM`: the build runs it and assembles its output. `modules/ieee802154/mac.py` does this to detect the start of frames in the sample ring and to transmit frames with cycle-exact timing.

## Pausing

**Stopping a program while it reads samples can hang the MAC bus**, and only `cyw_up()` recovers it. A test with 10000 stops at arbitrary moments hung in all three attempts. With `.rest`, 10000 stops succeeded at both 96 and 160 MHz.

`cyw_psm_stop()` and `cyw_psm_pause()` therefore set `ASK` and wait until the program reaches `.rest`. The program must check `ASK` at least every 0.5 ms, at a point where no sample read is in progress, and jump to `.rest`. Without this check, `cyw_psm_pause()` returns false after 1 ms and `cyw_psm_stop()` stops the program immediately, wherever it is.

Also pause the program before transmitting or restarting the capture. `NEWEST` may have any value when it resumes, so restart reading from there.

## Assembly language

One instruction per line; the last operand is the destination. `;` and `//` start a comment, `name:` defines a label, and `name = value` names a number, a register or a word of shared memory. Numbers can be expressions: `4 * SIZE + 1`.

| operand | |
|---|---|
| `r0` to `r63` | registers |
| `[5]` | word 5 of shared memory, 0 to 4095 |
| `[5,off0]` | word at address `spr060` + 5; `off1` uses `spr061`, and so on up to `off6` |
| `spr0AB` | MAC register, 000 to 3FF, hexadecimal. The CPU sees 000 to 1FF at `MAC_BASE + 0x400 + 2 * number` |
| -1024 to 1023 | immediate value in any instruction; `mov` accepts any 16-bit value |

At most one of the two inputs can be shared memory, and at most one a MAC register. The assembler checks this.

| instruction | |
|---|---|
| `mov a, d` | |
| `add` `sub` `and` `or` `xor` `nand a, b, d` | `nand` is `a & ~b`. `add.` and `sub.` set the carry, `addc` and `subc` use it |
| `sl` `sr` `sra` `rl` `rr a, b, d` | logical shift, arithmetic shift right, rotate; by b bits |
| `mul a, b, d` | unsigned; upper half to d, lower half to `spr06D` |
| `srx m, s, a, b, d` | extracts m + 1 bits starting at bit s of the 32-bit value b:a |
| `orx m, s, a, b, d` | rotates a left by s and inserts its m + 1 bits starting at bit s into b |
| `je` `jne a, b, L` | jump if equal / not equal |
| `jl` `jle` `jg` `jge a, b, L` | unsigned comparison; `jls` `jles` `jgs` `jges` are signed |
| `jand` `jnand a, b, L` | jump if `a & b` is nonzero / zero |
| `jzx` `jnzx m, s, a, b, L` | jump if the bits selected as in `srx` are all zero / not all zero |
| `jext` `jnext c, L` | jump if a hardware condition is true / false; 0x2F: block copy in progress |
| `jmp L`, `call L`, `ret` | |
| `.rest L` | see [Pausing](#pausing) |

## Instruction timing

| | cycles |
|---|---|
| most instructions, including access to shared memory or a MAC register | 1 |
| read and write shared memory in one instruction | 2 |
| `mul` | 4 |
| conditional jump, taken / not taken | 3 / 1 |
| using `[n,off0]` right after writing `spr060` | +3 |
| each concurrent CPU access to a MAC register | about +1 |

In cycle-counted code, the CPU must therefore not access the MAC or call `cyw_psm_...()`.

## Hardware access

The assembler predefines the names used below.

**Single sample.** Write the address, wait 4 cycles (other instructions can run), then read. Without the wait the data is wrong.

```
    orx 13, 2, r1, 2, SAMPLE    ; r1 = ring index; 4 * index | 2
    ...                         ; 4 instructions
    mov SAMPLE_LOW, r2          ; bits 15:0
    mov SAMPLE_HIGH, r3         ; bits 31:16
```

`NEWEST` is the index written last. The sample format is described in [cyw_radio.h](../chip/cyw_radio.h); values have 13 bits, and `sl v, 3` moves the sign to bit 15. To write a word, set `SAMPLE` to 4 * index, then `SAMPLE_LOW`, then `SAMPLE_HIGH`, which starts the write.

**Block copy to shared memory**, 256 bytes in 78 cycles, in the background:

```
    mov 0, COPY_ON
    mov 0x400, COPY_TO          ; byte address, i.e. word 0x200; advances, so set it every time
    mov r1, COPY_FROM           ; ring index
    mov 256, COPY_BYTES
    mov 0x805, COPY_ON
busy:
    jext 0x2F, busy             ; valid from a few cycles after the start
```

During the copy, nothing else may write to shared memory and the CPU must not read it; otherwise the copy loses a word.

**Sample playback.** `PLAY_START` and `PLAY_END` are the registers written by `cyw_radio_play_next()`.

**PHY registers**, about 10 cycles per access. The CPU must not use the PHY at the same time.

```
    mov 3, PHY_DATA             ; value first
    mov 0x4547, PHY             ; 0x4000 + register: write 3 to 0x547. 0x6000 + register: read into PHY_DATA
busy:
    jnzx 0, 14, PHY, 0, busy    ; bit 14: busy
```
