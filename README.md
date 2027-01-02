# cyw43-fun

[![build](https://github.com/MakerClassCZ/cyw43-fun/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/MakerClassCZ/cyw43-fun/actions/workflows/build.yml) [![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.25691660.svg)](https://doi.org/10.5281/zenodo.25691660)

A small SDK for running custom code on the CYW43439, the Wi-Fi/Bluetooth chip of the Raspberry Pi Pico W and Pico 2 W.

The chip contains three programmable processors and a 2.4 GHz radio:

| | clock | RAM | normally runs |
|---|---|---|---|
| Wi-Fi CPU, Cortex-M3 | 96 MHz | 512 KB | the Wi-Fi firmware |
| Bluetooth CPU, Cortex-M3 | 48 MHz | 160 KB | the Bluetooth firmware |
| PSM, a 16-bit controller in the Wi-Fi MAC | 96 MHz | 4096 words of shared memory | the Wi-Fi microcode |

cyw43-fun loads your programs into them from the Pico, either in place of the vendor firmware or, on the Wi-Fi CPU, alongside it with Wi-Fi still working. The PSM has cycle-exact timing and reads radio samples about three times faster than the Wi-Fi CPU, so it can watch the radio continuously.

What you can do with it:

- **Extra RAM and CPU time.** Up to 505 KB for a program without Wi-Fi, up to about 185 KB alongside it.
- **Thread, Zigbee and Matter** on an unmodified Pico W, plus a Wireshark sniffer.
- **HTTPS offload.** TLS runs in the chip and saves RAM and CPU time on the Pico.
- **Wi-Fi frames without vendor firmware.** The examples include ESP-NOW and a WPA2 client.
- **Raw radio access.** Receive samples at 20 or 40 MS/s, transmit at 40 MS/s, or use the board as an SDR receiver.
- **Bluetooth without vendor firmware.** The examples include an LE device for a phone and sound over classic Bluetooth. They are basic demonstrations without pairing and encryption.
- **Bluetooth through BTstack** with the vendor firmware, while the Wi-Fi CPU is free for your code, or custom GFSK packets without a stack.

Limits:

- A program running alongside the Wi-Fi firmware cannot use Bluetooth or the radio directly.
- The Wi-Fi CPU is slower than the Pico: one RP2040 core at 200 MHz is about 1.5 times faster. The bus between them carries about 4 MB/s, so offloading suits work with small inputs and results.

**Experimental and unofficial.** Not made or supported by Infineon or Raspberry Pi. Much of the chip documentation here comes from measurement and reverse engineering, and the API may still change. Tested on a Pico W module (PicoPad) and a Pico 2 W with pico-sdk 2.3.1 and Wi-Fi firmware 7.95.49.

**Build modes:**

| `cyw_add_program()` option | runs on | Wi-Fi | Bluetooth | direct radio access | memory |
|---|---|---|---|---|---|
| none, or `RADIO` | Wi-Fi CPU | no | yes, with the vendor firmware on the Bluetooth CPU | with `RADIO`; shares the antenna with Bluetooth | up to 505 KB |
| `BT` | Bluetooth CPU | no | without the vendor firmware, by writing registers: [docs/bluetooth.md](docs/bluetooth.md) | Bluetooth radio only | 160 KB |
| `WIFI` | Wi-Fi CPU, alongside the firmware | yes | no | no | up to about 185 KB |

## Example

`chip.c` runs on the Wi-Fi chip and blinks the LED, which is connected to that chip:

```c
#include "cyw_chip.h"

static uint32_t half_ms = 250, timer;
static bool on;

void cyw_loop(void) {                           // called repeatedly
    if (cyw_every_ms(&timer, half_ms)) {
        on = !on;
        cyw_pin_out(CYW_LED, on);
    }
}

CYW_CALL(void, blink, uint32_t ms) {            // callable from the Pico
    half_ms = ms;
    printf("now %lu ms\n", ms);
}
```

`main.c` runs on the Pico:

```c
#include "cyw/host.h"
#include "chip.h"                               // generated from chip.c

cyw_check(cyw_run(&chip));                      // powers the chip up, loads chip.c and starts it
cyw_check(chip_blink(100));                     // calls blink() on the chip
cyw_print_log();                                // [chip] now 100 ms
```

Crashes are reported with the source line and call stack:

```
[chip] crashed at chip.c:31: nothing answers at address 0x30000000, called from chip.c:44, chip.c:52
```

## Getting started

To try the examples without building anything, download the ready-made UF2 files from [Releases](https://github.com/MakerClassCZ/cyw43-fun/releases).

You need [pico-sdk](https://github.com/raspberrypi/pico-sdk) with its submodules (tested with 2.3.1), `arm-none-eabi-gcc`, CMake 3.20, Ninja and Python 3. The [Raspberry Pi Pico extension](https://marketplace.visualstudio.com/items?itemName=raspberry-pi.raspberry-pi-pico) for VS Code installs all of them.

```
git clone https://github.com/MakerClassCZ/cyw43-fun
python cyw43-fun/tools/new_project.py blink                    # or: blink --board pico2_w
cd blink
cmake -B build -G Ninja
cmake --build build
```

Hold BOOTSEL while plugging the board in, then copy `build/blink.uf2` to the drive that appears. The LED blinks, and the output of both programs appears on the USB serial port.

- With the VS Code extension, open the folder and use *Import Project*. Without it, set `PICO_SDK_PATH` first.
- The generated `CMakeLists.txt` contains the local path to the library. On another computer, pass `-DCYW43_FUN_PATH=/path/to/cyw43-fun`.
- On Windows without the extension, download prebuilt `picotool` and `pioasm` from [pico-sdk-tools](https://github.com/raspberrypi/pico-sdk-tools/releases) and set `picotool_DIR` and `pioasm_DIR` to the folders with `picotoolConfig.cmake` and `pioasmConfig.cmake`. Otherwise pico-sdk needs a Windows compiler to build them.
- On Windows, the paths of the project and pico-sdk must not contain accented characters.
- Warnings about missing lwIP and mbedTLS submodules can be ignored for this project.

To use the library in an existing project:

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
cyw_add_program(chip SOURCES chip.c)
target_link_libraries(my_project cyw_host chip)
```

`SOURCES` accepts multiple files. `cyw_host` cannot be linked together with `pico_cyw43_arch`; to keep Wi-Fi, see [Running alongside Wi-Fi](#running-alongside-wi-fi).

## Writing chip code

The full API is documented in [chip/cyw_chip.h](chip/cyw_chip.h).

- **Main loop.** `cyw_setup()` runs once, then `cyw_loop()` repeatedly. Calls from the Pico are handled between two iterations of `cyw_loop()`, so keep each one short. `cyw_loop()` does not run during a call; put time-critical work in `cyw_timer()`.
- **Standard library.** `printf()` and the functions of `string.h` and `math.h` work. There is no `malloc()`, `sprintf()` or operating system, and `float` is emulated in software.
- **Time.** `cyw_time_ms()`, `cyw_time_us()`, `cyw_every_ms()`, `cyw_wait_ms()`, `cyw_wait_us()`, `cyw_cycles()`.
- **Watchdog.** `cyw_watchdog(ms)` in `cyw_loop()` resets the chip when the program hangs or crashes. This also stops the transmitter. The Pico gets the error `CYW_E_RESET`, and `cyw_run()` loads the program again. Not available on the Bluetooth CPU or alongside the Wi-Fi firmware.
- **Interrupts and sleep.** `cyw_timer(us, handler)` calls a function periodically, `cyw_irq()` handles other interrupts. `cyw_sleep()` stops the CPU until the next interrupt (calls from the Pico wait until then), `cyw_sleep_until(condition)` until an interrupt makes the condition true. The power saving has not been measured.
- **DMA.** `cyw_dma_start(channel, to, from, bytes)` copies in the background, `cyw_dma_busy()` returns its state. On the Wi-Fi CPU it is about six times slower than `memcpy()` but uses almost no CPU time. On the Bluetooth CPU it is the fastest way to access Wi-Fi RAM.
- **ROM functions.** The Wi-Fi CPU has CRC32, MD5, SHA-1, SHA-256 and AES in ROM. They are about a third slower than optimized C but take no RAM: `#include "rom.h"` and `CYW_ROM(ROM_CRC32, (uint32_t)data, bytes, ~0u)`. Arguments are listed in [docs/registers.md](docs/registers.md#rom-functions), and `rom_crypto()` in [tests/api/calls.c](tests/api/calls.c) is an example.
- **Memory.** Code and static variables share 505 KB; the linker reports an overflow. `cyw_run()` reinitializes all variables.

## Host–chip communication

The build generates `chip.h` from `chip.c`, with a host function for each declaration below. The `chip` prefix is the name passed to `cyw_add_program()`. All functions return `CYW_OK` (0) or an error code; `cyw_strerror()` converts it to text.

| `chip.c` | Pico |
|---|---|
| `CYW_CALL(int, sum, int a, int b)` | `chip_sum(1, 2, &result)` |
| `CYW_CALL(void, get, const question_t *q, answer_t *a)` | `chip_get(&q, &a)` |
| `CYW_CALL(int, mean, const int16_t samples[256])` | `chip_mean(samples, &result)` |
| `CYW_SHARED(uint32_t, count) = 5;` | `chip_read_count(&n)`, `chip_write_count(n)` |
| `CYW_SHARED(uint16_t, table[100]);` | `chip_read_table(first, how_many, to)`, `chip_write_table(first, how_many, from)` |
| `CYW_QUEUE(line_t, lines, 8);` and `cyw_push(lines, &line);` | `int n = chip_pop_lines(to, most)`, `chip_lost_lines(&n)` |

**Calls**

- Up to 4 arguments: integers up to 32 bits, `bool`, `float`, structures and arrays. Structures and arrays are copied: `const` ones to the chip, the others back to the Pico, so the function must fill them completely. Pass `NULL` for results you do not need.
- Declare shared types and array sizes in a header and list it after `HEADERS`; `chip.h` then includes it:
  ```cmake
  cyw_add_program(chip SOURCES chip.c HEADERS types.h)
  ```
- Every call also has an asynchronous form:
  ```c
  chip_get_start(&q);
  while (!cyw_ready(&chip))
      draw();
  int error = chip_get_wait(&a);
  ```
  `chip_get_start()` returns an error if the chip is still busy. Pair each `_wait` with the `_start` of the same function.
- A call takes about 70 us, or about 250 us alongside Wi-Fi. Reading a small variable takes 12 us (measured on a Pico 2 W). For many small results use a queue or an array.
- The library is not thread-safe: call it from one core and not from interrupts.

**Shared variables and queues**

- Reads do not stop the chip, so a structure may be read while it is being updated. For a consistent copy, return it from a `CYW_CALL()`. If an interrupt handler (`cyw_timer()`, `cyw_irq()`, `cyw_wifi_on_packet()`) writes it, also copy it between `cyw_lock()` and `cyw_unlock()`.
- Queue items are always complete. `chip_pop_lines()` returns the number of items, 0 if the queue is empty, or a negative error. When the queue is full, `cyw_push()` returns false and drops the new item.
- Declare a flag that chip code polls as `CYW_SHARED(volatile bool, stop)`.

**Control functions** from [include/cyw/host.h](include/cyw/host.h):

| | |
|---|---|
| `cyw_run(&chip)`, `cyw_stop(&chip)` | start and stop a program |
| `cyw_set_timeout(&chip, 5000)` | call timeout, 1000 ms by default |
| `cyw_wait(&chip, 20000)` | wait for a `_start` call with a separate timeout |
| `cyw_print_log()` | print chip output and crash reports; call it regularly |
| `cyw_check(error)` | on an error, stop and keep printing the reason |
| `cyw_bus_error()` | check whether direct accesses such as `cyw_r32()` and `cyw_read()` succeeded |
| `cyw_wifi_set_mhz(192)`, `cyw_bt_set_mhz(120)` | set the CPU clocks before `cyw_run()` |
| `cyw_up()`, `cyw_down()` | power-cycle the chip; power it off |
| `cyw_pin_out(CYW_LED, true)`, `cyw_pin_in(CYW_USB_POWER)` | access the three chip pins from the Pico while the chip is powered; not with `cyw_wifi` |

**Overclocking.** The default clocks are 96 MHz (Wi-Fi CPU) and 48 MHz (Bluetooth CPU); anything above is overclocking. 192 and 120 MHz work at room temperature on the two boards tested. Changing the Wi-Fi CPU clock restarts the chip. The Bluetooth CPU clock can be changed at run time, but `cyw_dma_start()` returns false there above 48 MHz. Above 96 MHz radio signal quality drops slightly, which only matters at high Wi-Fi data rates.

### Troubleshooting

- **"the program crashed"**: call `cyw_print_log()`, then `cyw_run()` to restart. Compiler optimization can shift the reported line by one and hide small functions from the call stack. Null pointer accesses (addresses 0 to 0x7f) and stack overflows are detected just after the line that caused them. A large local array can skip over the stack guard.
- **"no answer in time"**: the call takes longer than `cyw_set_timeout()` allows, `cyw_loop()` does not return, or the CPU hangs. Writing to an unmapped address usually hangs the CPU without a crash report; narrow it down with `printf()`. If the call is only slow, wait again; until it finishes, other calls return "the program still works on the call before".
- **"the chip does not answer on the bus any more"**: reads return stale data. The usual cause is a host access to a block still in reset, such as the MAC before `cyw_radio_start()`. Recover with `cyw_up()`, or alongside Wi-Fi with `cyw43_arch_deinit()` and `cyw43_arch_init()`. Accesses to unmapped addresses are not detected.
- **"the chip was reset by its watchdog"**: the program did not call `cyw_watchdog()` in time. The crash report is lost with the reset; to find the cause, run without the watchdog.
- `cyw_run()` can restart a hung program, unless it accessed MAC, PHY or radio registers before `cyw_radio_start()`. In that case use `cyw_up()`, which takes 0.08 s, and load all programs again.

## Using the Bluetooth CPU

Add `BT` to build a program for the Bluetooth CPU. The same source can be built for both:

```cmake
cyw_add_program(wifi SOURCES work.c)
cyw_add_program(bt SOURCES work.c BT)
```
```c
cyw_check(cyw_run(&wifi));
cyw_check(cyw_run(&bt));                        // both are now running
wifi_primes_start(0, 1000);
bt_primes_start(1000, 2000);
wifi_primes_wait(&a);
bt_primes_wait(&b);
```

`examples/two_cpus` counts primes on both CPUs in 0.36 s. One RP2040 core at 125 MHz needs 0.78 to 0.80 s.

- The program can use the Bluetooth radio without the vendor firmware. [docs/bluetooth.md](docs/bluetooth.md) describes the procedures, `examples/ble_bare`, `classic_bare` and `classic_audio` use them.
- Only one program can be loaded after each `cyw_up()`.
- 128 KB is available for the program and 32 KB in the section `.ram2`.
- `CYW_SHARED()`, `CYW_QUEUE()`, and structures or arrays as call arguments are not supported, because the Pico cannot safely read the Bluetooth RAM while the CPU runs. The build reports an error.
- It can access Wi-Fi RAM. Declare an array as `CYW_SHARED(uint32_t, shared[1000])` in the Wi-Fi program, pass its address with `bt_fill(wifi_shared, 1000)`, and access it through `CYW_WIFI_RAM(address)`.
- Wi-Fi RAM is slow from here: a read in a loop takes 16 cycles at 48 MHz, against 8 cycles at 96 MHz on the Wi-Fi CPU. Use 32-bit accesses and copy data you read repeatedly.
- Do not disable interrupts (`cpsid i`); it blocks other accesses to its memory.
- `cyw_bt_random()` reads a hardware random number generator. It has not been evaluated for cryptographic use.

## Bluetooth with BTstack

The Bluetooth CPU can run its vendor firmware while your program uses the Wi-Fi CPU and its 512 KB. The Pico then has standard Bluetooth Classic and LE through BTstack.

```c
CYW_HCI_BUFFER(hci);                            // in chip.c: 8 KB packet buffer
```
```c
cyw_check(cyw_run(&chip));
cyw_btstack_init(&context, chip_hci);           // then use BTstack normally
hci_power_control(HCI_POWER_ON);
```
```cmake
target_link_libraries(my_project cyw_btstack pico_btstack_ble pico_btstack_classic pico_async_context_poll chip)
```

In `examples/bluetooth`, the Wi-Fi CPU scans the 13 Wi-Fi channels and the Pico serves the result over LE (for example to nRF Connect) and a Classic serial port. To use another stack, link `cyw_bluetooth` and call `cyw_hci_send()` and `cyw_hci_recv()` from [cyw/bluetooth.h](include/cyw/bluetooth.h).

- The firmware is taken from your pico-sdk. BTstack is its submodule `lib/btstack` and has a separate licence.
- Wi-Fi and Bluetooth share the antenna. `cyw_radio_start()` switches it to Wi-Fi; Bluetooth then still receives, but its transmissions do not get out. Call `cyw_radio_antenna(false)` to return it, and hold it only briefly.
- Call the library from the same context as BTstack.
- If a PC cannot connect over Bluetooth Classic, increase the page scan activity with `gap_set_page_scan_activity()`, as in the example.

### Custom packets and LE advertisements

With the vendor firmware running, the Bluetooth radio can also send and receive raw 1 Mb/s GFSK packets with a chosen frequency and access address, up to 250 bytes and a CRC. No pairing or Bluetooth stack is involved.

```c
cyw_check(cyw_up());
cyw_check(cyw_bt_firmware(0x70000));
cyw_check(cyw_bt_air_send(2460, 0x5a3c9617, "hello", 5));    // sender: repeats until the next call
```
```c
cyw_check(cyw_bt_air_listen(2460, 0x5a3c9617));              // receiver
int n = cyw_bt_air_recv(text, sizeof text);                  // length, or CYW_E_TIMEOUT if nothing new
```

A message is repeated until it is replaced or stopped: 1600 times per second up to 36 bytes, 800 times at 60 bytes. The receiver returns each message once. The radio is half-duplex and the transmit power is fixed. `examples/bt_air` is a serial chat between two Picos. `python/cyw.py` has the same functions as `c.bt_air_send()`, `c.bt_air_listen()` and `c.bt_air_recv()`.

`cyw_bt_adv_send()`, `cyw_bt_adv_listen()` and `cyw_bt_adv_recv()` send and receive standard LE advertisements. `examples/bt_adv` advertises as `cyw43-fun` and lists nearby devices. These functions do not make connections; use BTstack for them.

Both APIs are in [cyw/bluetooth.h](include/cyw/bluetooth.h). Link `cyw_bluetooth`; they cannot be combined with BTstack.

## Running alongside Wi-Fi

With `WIFI`, the program shares the Wi-Fi CPU with the vendor firmware and uses the time and memory it leaves free. The Pico keeps using `pico_cyw43_arch` and lwIP.

```cmake
cyw_add_program(chip SOURCES chip.c WIFI STACK 4096)
target_link_libraries(my_project cyw_wifi pico_cyw43_arch_lwip_threadsafe_background chip)   # not cyw_host
```
```c
cyw43_arch_init();
cyw43_arch_enable_sta_mode();                   // powers the chip up
cyw_check(cyw_run(&chip));                      // before or after joining a network
```

Calls, shared variables, queues, `printf()`, `cyw_timer()` and crash reports work as in the other modes. A crash stops only your program; Wi-Fi keeps running. The chip can also process network packets:

```c
bool cyw_wifi_on_packet(const uint8_t *frame, uint32_t bytes) {   // every received Ethernet frame
    ...                                                      // true = consumed, not passed to the Pico
}
cyw_wifi_send_packet(frame, bytes);
```

This lets the chip answer network requests while the Pico is busy or stopped. `tests/beside` does so for UDP port 7777.

- `cyw_wifi_on_packet()` and the `cyw_timer()` handler run in interrupt context. Keep them short; a crash there also stops Wi-Fi.
- End `cyw_loop()` with `cyw_sleep()`. Packets, calls and the timer wake it.
- A program stuck in a call cannot be stopped. `cyw_run()` returns an error until you call `cyw43_arch_deinit()` and `cyw43_arch_init()`.
- Load large programs before or right after joining a network, because free memory becomes fragmented. 56 KB is reserved for the firmware; if less would remain, `cyw_run()` reports that the program is too big. `cyw_stack_left()` returns the amount of stack never used.
- The build adds a small loader to a copy of the firmware from your pico-sdk. Only version 7.95.49 is supported; any other version stops the build. Do not publish the build folder, the firmware has a separate licence.
- Bluetooth, direct radio access, `cyw_irq()` and `cyw_up()` are not available in this mode.

## Third-party libraries

`cyw_add_library()` compiles C sources for the chip, and `LIBRARIES` links them:

```cmake
cyw_add_library(chip_lwip SOURCES ${lwip_sources} INCLUDES chip ${PICO_SDK_PATH}/lib/lwip/src/include OPTIONS -Os)
cyw_add_program(chip SOURCES chip.c WIFI STACK 9000 LIBRARIES chip_lwip)
```

[`examples/tls`](examples/tls) uses this to run lwIP, BearSSL and micro-ecc on the chip as a TLS 1.2 client. Its `tunnel.h` can be reused for any protocol over TLS.

## Radio

`cyw_add_program(chip SOURCES chip.c RADIO)` adds direct radio access. All functions are documented in [chip/cyw_radio.h](chip/cyw_radio.h).

**Receiving**

- Tuning from 2310 to 2860 MHz in steps of 48 Hz, in 43 us. Some boards also reach 2300 MHz. Reception of signals was tested from 2390 to 2500 MHz and with LTE at 2670 MHz. Manual or automatic gain, and a narrow filter for signals up to about 2 MHz wide.
- `cyw_radio_capture()` records 410 us at 20 MS/s and can stop on an event such as the start of a Wi-Fi frame.
- `cyw_radio_listen()` writes samples continuously at 40 MS/s into a 205 us ring buffer. The Wi-Fi CPU can read only part of them, even at 160 MHz.
- `cyw_radio_dbm()` returns the signal strength with the narrow filter, from -100 to about -60 dBm. The scale is derived from receiver noise, not a calibrated source: absolute values can be off by 5 dB, differences were accurate within 1 dB.
- `cyw_radio_level()` measures the received power in hardware, over up to 65535 samples at 20 MS/s. Useful for comparing channels.
- `cyw_radio_busy()` returns true while the channel is busy: a signal above the level set with `cyw_radio_busy_level()`, or a Wi-Fi frame. It reacts about 7 us after a signal starts. The level also decides when Wi-Fi frames wait for a free channel.
- `cyw_radio_zero()` removes the DC offset in 2 ms. The offset changes with every start, gain and frequency; at high gain it can reach half of the range and hide weak frames. Call it after `cyw_radio_listen()` and after each gain or frequency change.
- `cyw_radio_iq_fix()` corrects I/Q imbalance. It improves image rejection from 38–40 dB to at least 50 dB with a pair of values found for each board. Useful for recordings and spectra, not needed for decoding frames.
- The narrow filter mode always uses full input gain; gain steps only scale the output. A strong nearby transmitter overloads it at any setting, for example 0 dBm from an adjacent board.

**Transmitting**

- `cyw_radio_play_...()` transmits custom samples at 40 MS/s, at about -4 to 10 dBm. `cyw_radio_play_at()` starts at a given time and `cyw_radio_play_then()` adds 1 us segments, so a signal can have any length.
- The sample memory is shared between receiving and transmitting. Switching takes 10 to 50 us.
- You are responsible for complying with local radio regulations. As a guard against a forgotten retune, `cyw_radio_play_...()` refuses carriers outside 2400 to 2483 MHz unless the program is built with `OPTIONS -DCYW_RADIO_PLAY_ANYWHERE`; frames sent by the Wi-Fi modem are not checked. This is not a certified transmitter, and its spectrum was only compared with that of other boards.

**Wi-Fi frames**

- [chip/cyw_rx.h](chip/cyw_rx.h) receives long frames into RAM by DMA; without it only the first 512 bytes are readable. Frames of up to 1500 bytes at 24 Mb/s are received with practically no loss. See `tests/rx.c`.
- [chip/cyw_ccmp.h](chip/cyw_ccmp.h) uses the MAC hardware for WPA2 AES encryption and decryption. The result is known at the end of the frame, early enough to acknowledge it at 96 MHz. See `examples/wifi_bare`.

**Other**

- `cyw_radio_temperature()` reads the chip temperature sensor in degrees Celsius. With the pico-sdk Wi-Fi firmware, read the variable `phy_tempsense` with `cyw43_ioctl()` while the radio is on.
- `cyw_radio_start()` calls functions in the chip ROM and refuses to run if the ROM fingerprint does not match. The channel table is extracted from the Wi-Fi firmware in your pico-sdk during the build.

### PSM

The PSM handles tasks that need exact timing or continuous sample processing while the Wi-Fi CPU does something else. It has its own instruction set; the library includes an assembler:

```cmake
cyw_add_program(chip SOURCES chip.c RADIO PSM peak.psm)
```

[chip/cyw_psm.h](chip/cyw_psm.h) loads, starts, pauses and stops the program. [docs/psm.md](docs/psm.md) describes the processor and the assembler. `examples/psm` reports the peak signal level of every 100 ms, checking about 4 million samples per second at 96 MHz.

## Protocols

[modules/ieee802154](modules/ieee802154) implements the IEEE 802.15.4 radio used by Thread and Zigbee: receiving, acknowledgements, clear channel assessment, transmitting and retries. To add it to a project:

```cmake
include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)
target_link_libraries(my_project cyw_host cyw_154)
```

[modules/gfsk1m](modules/gfsk1m) sends and receives bits at 1 Mb/s with the modulation of Bluetooth LE or of the nRF24. `examples/microbit` is a complete protocol on top of it, in about 130 lines.

The examples below have READMEs with requirements, test results and limitations. Those marked \* overclock the Wi-Fi CPU to 160 MHz.

| Wi-Fi | |
|---|---|
| [`espnow`](examples/espnow) | ESP-NOW with the standard Wi-Fi firmware, also while connected to a network. Does not need this library |
| [`espnow_bare`](examples/espnow_bare) | ESP-NOW without vendor firmware, with optional encryption |
| [`wifi_bare`](examples/wifi_bare) | WPA2 client without vendor firmware, about 5 Mb/s. An experiment; for products use the pico-sdk driver |

| Thread and Zigbee | |
|---|---|
| [`ieee802154`](examples/ieee802154) \* | prints received frames on USB and sends text to another board |
| [`sniffer`](examples/sniffer) \* | live capture in [Wireshark](https://www.wireshark.org) |
| [`sniffer_dual`](examples/sniffer_dual) \* | live capture of two channels 10 MHz apart |
| [`thread`](examples/thread) \* | Thread end device with [OpenThread](https://github.com/openthread/openthread) |
| [`zigbee`](examples/zigbee) \* | Zigbee light with [avr-zigbee](https://github.com/dantudose/avr-zigbee) |
| [`matter`](examples/matter) \* | Matter light over Thread with [matter-c](https://github.com/esp-dev/matter-c), for example for Home Assistant |

| Other 2.4 GHz devices | |
|---|---|
| [`nrf24`](examples/nrf24) \* | exchanges messages with nRF24L01+ devices, with acknowledgements, at 250 kb/s to 2 Mb/s |
| [`microbit`](examples/microbit) \* | exchanges radio messages with the BBC micro:bit, from MakeCode or MicroPython |
| [`ble_bare`](examples/ble_bare) | Bluetooth LE device without vendor firmware: a phone switches the LED and reads the temperature. An experiment; for products use BTstack |
| [`classic_bare`](examples/classic_bare) | classic Bluetooth (BR) device without vendor firmware: a computer finds it by name, connects and gets an L2CAP echo. An experiment without services and pairing |
| [`classic_audio`](examples/classic_audio) | sound from one board to another over classic Bluetooth without vendor firmware, with repeated packets and adaptive channels. Not for headphones or phones |
| [`ble_long_range`](examples/ble_long_range) \* | receives and sends Bluetooth LE Long Range advertisements (LE Coded PHY), decodes the Remote ID of drones |
| [`elrs`](examples/elrs) \* | shows the sticks and switches of an ExpressLRS 2.4 GHz transmitter, on USB and on the PicoPad. Receives only |

[modules/stream](modules/stream) receives 1 000 000 samples per second without gaps and changes the frequency at a given sample, for decoders of your own that run on the Pico.

| Signals | |
|---|---|
| [`sdr`](examples/sdr) \* | SDR receiver for SDR++, GNU Radio and others, 250 000 samples per second without gaps |
| [`lte`](examples/lte) \* | finds LTE cells in band 7 and reads operator and cell identity. Python, uses the firmware of `sdr` |
| [`motion`](examples/motion) | detects moving people from the Wi-Fi signal of an access point (CSI), without joining the network |
| [`picopad`](examples/picopad) \* | app for the PicoPad: spectrum, Wi-Fi networks, Bluetooth LE, Thread and Zigbee, SDR for SDR++ and for a web page |
| [`psm`](examples/psm) | peak signal level measured by the PSM |

## Python

Flash `examples/monitor` and install `pyserial` and `numpy` to access the chip from a PC:

```python
from cyw import Chip                            # python/cyw.py
c = Chip("COM5"); c.up(96)
hex(c.r32("CC_CHIP_ID"))                        # registers by name or address
c.radio(); c.tune(2437); c.gain(24)             # MHz, also 2437.25
c.temperature()                                 # chip temperature in degrees Celsius
c.iq_fix(4, 26)                                 # I/Q correction, values differ per board: cyw_radio.h
iq = c.capture()                                # 8192 complex samples, 410 us
c.capture(event=26)                             # stops at the start of a Wi-Fi frame
c.get("PHY_GAIN_DIG.STEP")
```

It can also load chip programs, without CMake or a Pico program. Build one with `python tools/chip_build.py blink.c`:

```python
p = c.load("blink.bin")                         # or c.bt_load() for a program built with --bt
p.blink(100)                                    # crashes are reported here too
print(p.log())
p.read("table")                                 # a global variable as bytes; also p.write("table", data)
p.pop("lines")                                  # items waiting in a queue
```

`chip_build.py` creates `blink.bin` and `blink.json`; keep them together, the second one holds names and line numbers. `c.load()` replaces the monitor code on the chip. To use radio registers and `c.capture()` again, call `c.up()`.

## Repository

To build the examples, set `PICO_SDK_PATH` and run `cmake -S examples -B build -G Ninja -DPICO_BOARD=pico_w`, then `cmake --build build`.

| | |
|---|---|
| `include/cyw/`, `host/` | Pico side of the library |
| `chip/` | chip side of the library |
| `modules/` | chip programs shared by several examples |
| `examples/` | the examples above, and `led`, a basic one |
| `docs/registers.md` | known registers, with a confidence level for each entry |
| `docs/psm.md` | PSM and its assembler, `tools/psm.py` |
| `docs/bluetooth.md` | Bluetooth without the vendor firmware: the register sequences, step by step |
| `regs/` | register tables; `tools/gen_regs.py` generates the headers and the document |
| `template/` | project template for `new_project.py` |
| `AGENTS.md` | overview for AI coding agents: what the library can do and how to add it to a project |
| `tests/offline.py` | generator, Python API and host tests with a simulated bus, using GCC and arm-none-eabi-gcc |
| `tests/emulate.py` | optional chip tests with Unicorn 2 after building examples with `-DCYW_GUARD=1` |
| `tests/board.py` | board test through the monitor, about a minute |
| `tests/air.py` | radio test with two boards running the monitor |
| `tests/psm.py` | tests of the assembler and, with a board running the monitor, the PSM |
| `tests/rx.c` | receiving long Wi-Fi frames by DMA |
| `tests/elrs.py` | the decoder and hop tracking of `examples/elrs` on a PC, needs gcc |
| `tests/beside.py` | test of the `WIFI` mode, with `tests/beside` on the board |
| `tests/api`, `tests/host_log` | host–chip communication tests; `host_log` prints the result on USB |
| `tests/bt_bus` | passive BLE reception interleaved with RAM transfers. Build with `-DCYW_GUARD=1` and open USB serial to run |
| `tests/bt.py` | connects from a Windows PC to `examples/bluetooth` or `tests/bt_echo` |

Wi-Fi CPU memory map: vectors at 0, mailbox at 0xc0, 0x100 to 0x3ff reserved for the ROM, program from 0x400, stack below 0x7f7c0, then the log buffer and the Bluetooth CPU mailbox.

## Citation

The DOI [10.5281/zenodo.25691660](https://doi.org/10.5281/zenodo.25691660) covers all versions; each release also has a separate DOI on Zenodo. The citation data is in [CITATION.cff](CITATION.cff).

## Licence

MIT, see [LICENSE](LICENSE). Three files on the Pico side are based on pico-sdk code and also keep its licence, see [LICENSE-pico-sdk.txt](LICENSE-pico-sdk.txt). In `examples/matter`, the matter-c patch and `identity.h` are Apache-2.0, see [LICENSE-Apache-2.0.txt](examples/matter/LICENSE-Apache-2.0.txt). The font in `examples/picopad` is under the SIL Open Font License 1.1, see [LICENSE-Terminus.txt](examples/picopad/LICENSE-Terminus.txt).

This repository contains no vendor firmware. The build takes it from your pico-sdk and includes it in the UF2 file; in `WIFI` mode it is also modified. Check the firmware licence before distributing such a UF2 file.

The name is a nod to [ch32fun](https://github.com/cnlohr/ch32fun).
