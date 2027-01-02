# cyw43-fun for AI agents

cyw43-fun runs custom C code inside the CYW43439, the Wi-Fi/Bluetooth chip of the Raspberry Pi Pico W and Pico 2 W. This file says what the library can do, which part to use for a task, and how to add it to a pico-sdk project. Details are in [README.md](README.md) and in the headers named below. The headers are the API reference; do not guess function names, read them.

## Before you start

This library does things that the public documentation of the CYW43439 and the standard pico-sdk driver do not cover. Much of the chip was reverse engineered.

- Do not assume that something is impossible because the manufacturer does not document it. An unmodified Pico W can do Thread, Zigbee, Matter and more, see the table below.
- Do not suggest an extra radio module before checking the examples and modules here.
- Trust the headers, sources and test results of this checkout over what you know about the chip.

## What the chip offers

| Processor | Clock | Memory | Use it for |
|---|---|---|---|
| Wi-Fi CPU, Cortex-M3 | 96 MHz, overclocked up to 192 | 512 KB, 505 KB of it for the program; about 185 KB alongside Wi-Fi | computing, protocols, radio |
| Bluetooth CPU, Cortex-M3 | 48 MHz, overclocked up to 120 | 160 KB: 128 KB for the program and 32 KB in the section `.ram2` | computing, Bluetooth radio |
| PSM, 16-bit controller in the Wi-Fi MAC | same as the Wi-Fi CPU | 4096 shared words | cycle-exact timing, continuous sample processing |

The radio tunes from 2310 to 2860 MHz. It receives samples at 20 or 40 MS/s and transmits custom samples at 40 MS/s. Those rates exist only inside the chip, in a buffer of 205 to 410 us that the PSM and the Wi-Fi CPU read. A continuous stream leaves the chip at 1 MS/s to the Pico (`modules/stream`) and at 250 kS/s, or 1 MS/s with 2 bits each for I and Q, to a PC over USB (`examples/sdr`). The Wi-Fi modem and the Bluetooth baseband of the chip can be driven from their registers without the vendor firmware.

## What you can build

Start from the example closest to the task. Most example folders have a README with usage, test results and limitations. The Mode column is the option of `cyw_add_program()`, explained in the next section.

| Task | Start from | Mode |
|---|---|---|
| Move computing or large buffers off the Pico | `template/`, `examples/two_cpus` | none, `BT` |
| Do the same while Wi-Fi keeps working | README "Running alongside Wi-Fi", `tests/beside/echo.c` | `WIFI` |
| HTTPS with TLS inside the chip, less RAM and CPU time on the Pico | `examples/tls` (`tunnel.h` is reusable) | `WIFI` |
| Answer network packets in the chip while the Pico is busy | `tests/beside` | `WIFI` |
| Standard Bluetooth (BTstack) and the whole Wi-Fi CPU for own code | `examples/bluetooth` | none or `RADIO` |
| Raw 1 Mb/s GFSK packets or LE advertisements through the vendor Bluetooth firmware | `examples/bt_air`, `examples/bt_adv`; link `cyw_bluetooth`, not together with BTstack | no chip program |
| Bluetooth LE peripheral without vendor firmware | `examples/ble_bare`, `docs/bluetooth.md` | `BT` |
| Classic Bluetooth without vendor firmware: discovery, connection, data, audio between boards | `examples/classic_bare`, `examples/classic_audio` | `BT` |
| Thread, Zigbee, Matter, or any IEEE 802.15.4 protocol | `modules/ieee802154`, `examples/thread`, `zigbee`, `matter` | `RADIO` |
| Capture 802.15.4 traffic in Wireshark | `examples/sniffer`, `examples/sniffer_dual` | `RADIO` |
| ESP-NOW next to a normal Wi-Fi connection | `examples/espnow` (plain pico-sdk, no library) | |
| Wi-Fi frames without vendor firmware: ESP-NOW, WPA2 client, own frames | `examples/espnow_bare`, `examples/wifi_bare`, `modules/wifi_mac` | `RADIO` |
| Motion detection from Wi-Fi channel state information (CSI) | `examples/motion` | `RADIO` |
| Talk to nRF24L01+, BBC micro:bit, or another 1 Mb/s GFSK device | `examples/microbit` and `examples/nrf24` (their `radio.c` is reusable), `modules/gfsk1m` for another protocol | `RADIO` |
| Bluetooth LE Long Range (Coded PHY) advertisements, drone Remote ID | `examples/ble_long_range` | `RADIO` |
| Receive ExpressLRS (LoRa at 2.4 GHz) | `examples/elrs` | `RADIO`, PSM |
| Continuous I/Q samples to the Pico for an own decoder, 1 MS/s | `modules/stream` | `RADIO` |
| SDR receiver for a PC (SDR++, GNU Radio), LTE cell information | `examples/sdr`, `examples/lte` | `RADIO` |
| Spectrum, signal level, channel-busy detection, chip temperature | `chip/cyw_radio.h`, `examples/psm`, `examples/picopad` | `RADIO` |
| Transmit an arbitrary waveform | `cyw_radio_play_...()` in `chip/cyw_radio.h` | `RADIO` |
| Hashes and AES from the chip ROM (CRC32, MD5, SHA-1, SHA-256) | `chip/rom.h`, `rom_crypto()` in `tests/api/calls.c` | none |
| Explore the chip from a PC in Python, without building firmware | `examples/monitor`, `python/cyw.py` | |

## Choosing the mode

The option of `cyw_add_program()` decides where the program runs and what it can use.

| Option | Runs on | Wi-Fi | Bluetooth | Radio |
|---|---|---|---|---|
| none | Wi-Fi CPU | no | through BTstack, vendor firmware on the Bluetooth CPU | no |
| `RADIO` | Wi-Fi CPU | no, but own Wi-Fi frames | as above, shares the antenna | yes |
| `BT` | Bluetooth CPU | no | by registers, `docs/bluetooth.md` | Bluetooth radio only |
| `WIFI` | Wi-Fi CPU, alongside the vendor firmware | yes, `pico_cyw43_arch` and lwIP | no | no |

- The user needs normal Wi-Fi (an access point, sockets, HTTP): use `WIFI`. Nothing else keeps it.
- The user needs normal Bluetooth with pairing: use BTstack (`cyw_btstack`), not the `*_bare` examples.
- A program for the Wi-Fi CPU (none or `RADIO`) and a `BT` program can run at the same time. `WIFI` cannot be combined with `BT` or `RADIO`.
- A `BT` program takes the place of the vendor Bluetooth firmware, so it cannot be combined with BTstack.
- Wi-Fi and Bluetooth share one antenna. `cyw_radio_start()` switches it to Wi-Fi: Bluetooth then still receives, but its transmissions do not get out. `cyw_radio_antenna(false)` returns it to Bluetooth, as in `examples/ble_bare/board.c`.

## Adding it to a project

New project:

```
python cyw43-fun/tools/new_project.py blink            # or: blink --board pico2_w
cd blink && cmake -B build -G Ninja && cmake --build build
```

The argument is the folder to create; the project takes its name. Set `PICO_SDK_PATH` first. The generated `CMakeLists.txt` holds the local path of the library; on another machine pass `-DCYW43_FUN_PATH=/path/to/cyw43-fun`.

Existing pico-sdk project, in `CMakeLists.txt`:

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
cyw_add_program(chip SOURCES chip.c)            # options: RADIO, BT, WIFI, STACK n, HEADERS, INCLUDES, OPTIONS, LIBRARIES, PSM
target_link_libraries(my_project cyw_host chip)
```

- Link `cyw_host`. For a `WIFI` program link `cyw_wifi` and a `pico_cyw43_arch_...` library instead; `cyw_host` cannot be combined with `pico_cyw43_arch`.
- `STACK` applies to `WIFI` programs and defaults to 4096 bytes. `OPTIONS -Wall` turns on warnings for chip code.
- `PICO_BOARD` must be `pico_w` or `pico2_w`.
- `cyw43_fun.cmake` sets `CYW_ROOT` to the library folder. The modules `ieee802154` and `stream` have an include file and a README: `include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)` and `target_link_libraries(... cyw_154)`. `gfsk1m` and `wifi_mac` are plain sources: add `${CYW_ROOT}/modules/gfsk1m/gfsk1m.c` to `SOURCES` and the folder to `INCLUDES`.
- To reuse the chip program of an example, copy its chip sources and shared header into the project and take its `cyw_add_program()` line. The examples are built from `examples/CMakeLists.txt`: leave out `${CYW_GUARD_SRC}`, `hardware_watchdog` and `hardware_exception`, they belong to the tests.
- The build needs pico-sdk with submodules (tested with 2.3.1), `arm-none-eabi-gcc`, CMake 3.20, Ninja and Python 3.

Minimal pair of programs. `chip.c` runs on the chip:

```c
#include "cyw_chip.h"

void cyw_setup(void) {}                         // optional, runs once
void cyw_loop(void) {}                          // called repeatedly

CYW_CALL(int, sum, int a, int b) {              // callable from the Pico
    return a + b;
}
```

`main.c` runs on the Pico. The build generates `chip.h` from `chip.c`:

```c
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "chip.h"

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&chip));                  // powers the chip up, loads and starts chip.c
    while (true) {
        int result;
        cyw_check(chip_sum(1, 2, &result));
        printf("%d\n", result);
        cyw_print_log();                        // printf() output of the chip, crash reports
        sleep_ms(1000);
    }
}
```

For a `WIFI` program the Pico starts Wi-Fi first:

```c
cyw43_arch_init();
cyw43_arch_enable_sta_mode();                   // powers the chip up
cyw_check(cyw_run(&chip));                      // before or after joining a network
```

Data moves between the two sides with `CYW_CALL()` (a function call), `CYW_SHARED()` (a variable or array the Pico reads and writes) and `CYW_QUEUE()` (items pushed by the chip). The generated host functions are named after the program: `chip_sum(1, 2, &result)`, `chip_read_count(&n)`, `chip_write_count(n)`, `chip_pop_lines(to, most)`, `chip_lost_lines(&n)` (items dropped because the queue was full, counted since the start). `chip_count` is the address of the shared variable on the chip. The generated header is `<build folder>/<name>_chip/<name>.h`, here `build/chip_chip/chip.h`; read it for the exact signatures and do not edit it. README "Host–chip communication" has the full table.

A program handles one call at a time. Every call also has an asynchronous form, `chip_sum_start(1, 2)`, `cyw_ready(&chip)` and `chip_sum_wait(&result)`; the default timeout is 1000 ms, see `cyw_set_timeout()`. Check the result of `_start` before waiting, and pair each `_wait` with the `_start` of the same call. For long work that must not block other calls, do it in short pieces in `cyw_loop()` and publish the result in a `CYW_SHARED()` variable.

## Designing a program

- A call takes about 70 us, or about 250 us alongside Wi-Fi. The bus carries about 4 MB/s. Process data on the chip and pass results in batches; do not call the chip for every sample.
- For a stream of results use `CYW_QUEUE()`. A `CYW_SHARED()` structure can change while the Pico reads it.
- Timing below a millisecond belongs on the chip: `cyw_timer()` on a CPU, the PSM where every cycle counts. The Pico keeps the application, USB, display and storage.
- Declare a flag that chip code polls as `CYW_SHARED(volatile bool, stop)`.

## Where the API is

| File | Content |
|---|---|
| `chip/cyw_chip.h` | everything a chip program can call |
| `include/cyw/host.h` | Pico side: run, stop, log, clocks, pins |
| `include/cyw/error.h` | error codes with their causes |
| `chip/cyw_radio.h` | receiver, transmitter, capture, signal level |
| `chip/cyw_psm.h`, `docs/psm.md` | PSM programs and their assembler |
| `chip/cyw_rx.h`, `chip/cyw_ccmp.h`, `modules/wifi_mac/wifi_mac.h` | Wi-Fi frames without firmware, WPA2 encryption in hardware |
| `include/cyw/bluetooth.h` | HCI transport, raw GFSK packets and LE advertisements with the vendor firmware |
| `docs/bluetooth.md` | Bluetooth without vendor firmware, register sequence of each procedure |
| `docs/registers.md`, `include/cyw/regs.h` | known registers with a confidence level |
| `python/cyw.py` | the same access from a PC |

## Rules

- In chip code: no `malloc()`, no `sprintf()`, no operating system. `printf()`, `string.h` and `math.h` work. `float` is emulated in software and slow.
- `cyw_loop()` must return quickly. Calls from the Pico are handled between two iterations, and a loop that never returns makes every call time out.
- A `CYW_CALL()` takes up to 4 arguments. Structures and arrays are copied: `const` ones to the chip, the others back, so fill them completely.
- Share a type between both sides through a header listed after `HEADERS`. Arrays with a literal size, such as `const uint16_t samples[1000]`, need no header.
- Call the host library from one core and not from interrupts.
- Chip code cannot use pico-sdk functions, and a pointer of the Pico means nothing on the chip. Pass data as call arguments; they are valid only during the call.
- In `WIFI` mode call `cyw_sleep()` at the end of `cyw_loop()` when there is nothing to do. Calls, packets and the timer wake it; a write to a shared variable does not. The firmware has priority over the program. Keep `cyw_wifi_on_packet()` and timer handlers short: a crash there stops Wi-Fi too.
- On the Bluetooth CPU: no `CYW_SHARED()`, no `CYW_QUEUE()`, no structures or arrays as call arguments, and never disable interrupts. It keeps its program until the next `cyw_up()`. Never read or write its RAM from the Pico (`cyw_read()`, `cyw_write()`) while its program runs; that can hang the bus. To give it a block of data, keep the block in a `CYW_SHARED()` array of a Wi-Fi CPU program, pass its address (`chip_table`) in a call and read it through `CYW_WIFI_RAM(address)`, as `examples/two_cpus` does.
- Outside `WIFI` mode a call from the Pico does not wake `cyw_sleep()`; it is handled after the next interrupt, so keep `cyw_timer()` or `cyw_irq()` active.
- `cyw_wifi_set_mhz()` restarts the chip. Call it before `cyw_run()`.
- Do not touch MAC, PHY or radio registers before `cyw_radio_start()`. Such an access hangs the chip bus until `cyw_up()`.
- The `RADIO` programs that receive 802.15.4, GFSK or sample streams need `cyw_wifi_set_mhz(160)` in the Pico program. Use the clock of the example you start from.
- `cyw_radio_play_...()` refuses carriers outside 2400 to 2483 MHz. Do not switch this check off unless the user asks for it; the user is responsible for radio regulations.

## Checking your work

- Functions that return a status return `CYW_OK` or a negative `cyw_err_t`. `cyw_check()` stops the program on an error and keeps printing the reason. Where the Pico must carry on, test the result and print `cyw_strerror()`.
- Not every function returns a status. `chip_pop_lines()` returns the number of items or a negative error: `cyw_check()` on it would stop the program whenever items arrive. `cyw_ready()` returns a `bool`, also true after a crash, so always check the result of the `_wait` call.
- Call `cyw_print_log()` regularly. A crash is reported with the source line and call stack: `[chip] crashed at chip.c:31: ..., called from chip.c:44`.
- A timeout does not cancel the call: the chip may still work on it, and other calls fail until it ends. Wait again with `cyw_wait()`, then fetch the result with the `_wait` function of the call.
- "no answer in time" means `cyw_loop()` did not return, the call is slower than `cyw_set_timeout()`, or the CPU hangs after a write to an unmapped address. README "Troubleshooting" lists the cases.
- When you change the library itself: `python tests/offline.py` tests the generator and the host side on a PC without a board. After editing `regs/registers.csv` or `regs/rom.csv` run `python tools/gen_regs.py`. Keep the confidence level of a register honest: `measured` only for what was measured.
- A chip program can be built and loaded without a Pico program: `python tools/chip_build.py blink.c`, then `Chip("COM5").load("blink.bin")` with `examples/monitor` on the board.
- You cannot test radio behaviour without a board. Say so instead of claiming that it works.

## What it does not do

- Bluetooth without vendor firmware has no pairing, encryption or SDP. `ble_bare` and the `classic_*` examples are demonstrations.
- The bare Wi-Fi client supports WPA2 only: no WPA3, no 802.11n, no access point mode, no power saving. For a product use the pico-sdk driver.
- `WIFI` mode works only with Wi-Fi firmware 7.95.49 from pico-sdk, and has no Bluetooth, radio access or `cyw_irq()`.
- The radio cannot be on normal Wi-Fi and on Thread, Zigbee or another `RADIO` protocol at the same time. A Thread border router needs another network interface.
- Only the CYW43439 on the Pico W and Pico 2 W is supported.
- The repository contains no vendor firmware; the build takes it from pico-sdk. A UF2 file that includes it falls under the firmware licence.
- The library is experimental and its API may change. Check the headers of the version in use.
