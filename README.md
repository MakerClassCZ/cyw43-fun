# cyw43-fun

A small SDK for running your own programs inside the Wi-Fi chip of the Raspberry Pi Pico W and Pico 2 W.

The CYW43439 is a computer of its own: a Cortex-M3 at 96 MHz with 512 KB of RAM, a second one at 48 MHz with 160 KB, and a 2.4 GHz radio. Normally it runs a closed firmware. This library starts it without that firmware, so all of it is yours. Or it puts a smaller program next to the firmware, and Wi-Fi goes on.

**A plain Pico W as a Thread or Zigbee device, with no extra hardware.** The Wi-Fi chip on the board becomes the radio. The examples join a Thread network you already have, or a Zigbee coordinator as a light, see [`examples/thread` and `examples/zigbee`](examples), and `examples/sniffer` shows both in Wireshark.

**It is for you if** you

- do not need Wi-Fi in your project and want the memory: a Pico W has 264 KB, the chip adds 512 KB,
- do need Wi-Fi and want a part of the work, or all of it, done in the chip: up to about 185 KB for code and data,
- have work that can run next to your program, and the results are small,
- want HTTPS without its memory and work in the Pico: TLS can run in the chip,
- want to see how the chip and its radio work: registers with names, raw samples at 20 or 40 MS/s,
- want a radio of your own at 2.4 GHz, receiving and transmitting: Thread and Zigbee frames and a receiver for SDR programs are among the examples,
- want Bluetooth, and more memory next to it.

**It is not for you if** you

- need Wi-Fi and Bluetooth or the radio at the same time: a program next to Wi-Fi has neither,
- look for speed: at 96 MHz one RP2040 core at 200 MHz is about 1.5 times faster, and data go through a bus with 2 to 3 MB/s.

**Experimental and unofficial.** Not made or supported by Infineon or Raspberry Pi. Much of what it knows about the chip comes from measuring and reverse engineering, and functions can still change. Tested on a Pico W module (PicoPad) and a Pico 2 W with pico-sdk 2.3.1 and Wi-Fi firmware 7.95.49.

**What can run together:**

| you build | Wi-Fi | Bluetooth | the radio yourself | memory for you |
|---|---|---|---|---|
| a program with `cyw_host` | no | yes, with the official firmware in the second processor | yes, takes turns with Bluetooth | up to 505 KB |
| one more with `BT` | no | no | only the first program | 160 KB more |
| a program with `WIFI` | yes | no | no | up to about 185 KB |

## What it looks like

`chip.c` runs in the chip. It blinks the LED, which hangs on that chip:

```c
#include "cyw_chip.h"

static uint32_t half_ms = 250, timer;
static bool on;

void cyw_loop(void) {                           // over and over
    if (cyw_every_ms(&timer, half_ms)) {
        on = !on;
        cyw_pin_out(CYW_LED, on);
    }
}

CYW_CALL(void, blink, uint32_t ms) {            // the Pico can call this
    half_ms = ms;
    printf("now %lu ms\n", ms);
}
```

`main.c` runs in the Pico:

```c
#include "cyw/host.h"
#include "chip.h"                               // made from chip.c

cyw_check(cyw_run(&chip));                      // switches the chip on, loads chip.c and starts it
cyw_check(chip_blink(100));                     // calls blink() in the chip
cyw_print_log();                                // [chip] now 100 ms
```

If the program in the chip crashes, you learn where:

```
[chip] crashed at chip.c:31: nothing answers at address 0x30000000, called from chip.c:44, chip.c:52
```

## Your first project

You need [pico-sdk](https://github.com/raspberrypi/pico-sdk) with its submodules (tested with 2.3.1), `arm-none-eabi-gcc`, CMake 3.20, Ninja and Python 3. The [Raspberry Pi Pico extension](https://marketplace.visualstudio.com/items?itemName=raspberry-pi.raspberry-pi-pico) of VS Code installs all of them except this library.

```
git clone https://github.com/MakerClassCZ/cyw43-fun
python cyw43-fun/tools/new_project.py blink                    # or: blink --board pico2_w
cd blink
cmake -B build -G Ninja
cmake --build build
```

Hold BOOTSEL while you plug the board in, and copy `build/blink.uf2` to the drive that shows up. The LED blinks, and the serial port of the board shows what both programs print.

- Without the extension, set `PICO_SDK_PATH` to the folder with pico-sdk first.
- `CMakeLists.txt` holds the path of the library on your computer. Elsewhere, add `-DCYW43_FUN_PATH=/path/to/cyw43-fun`.
- With the extension, open the folder in VS Code and use *Import Project*.
- On Windows without the extension you also need the ready-made `picotool` and `pioasm` from [pico-sdk-tools](https://github.com/raspberrypi/pico-sdk-tools/releases), or pico-sdk wants a compiler for Windows to build them. Unpack them and set `picotool_DIR` and `pioasm_DIR` to the folders with `picotoolConfig.cmake` and `pioasmConfig.cmake`.
- On Windows the path of the project and of pico-sdk must not have letters with accents.

- pico-sdk prints a few warnings about lwIP and mbedTLS if you did not download these submodules. They do not matter here.

To add the chip to a project you already have:

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
cyw_add_program(chip SOURCES chip.c)
target_link_libraries(my_project cyw_host chip)
```

Several files are fine too: `SOURCES chip.c filter.c`. It cannot be in one program with `pico_cyw43_arch`.

## Writing for the chip

Everything is described in [chip/cyw_chip.h](chip/cyw_chip.h). In short:

- `cyw_setup()` runs once, `cyw_loop()` over and over. Between two passes of `cyw_loop()` the calls from the Pico are served, so do not stay in it for long. During a call `cyw_loop()` stands still: what must go on belongs into `cyw_timer()`, for example measuring and `cyw_push()`.
- `CYW_CALL()` makes a function the Pico can call, `CYW_SHARED()` a variable it can read and write, `CYW_QUEUE()` a queue of results it can collect. See the next chapter.
- There is `printf()`, `memcpy()`, `memset()`, time (`cyw_time_ms()`, `cyw_time_us()`, `cyw_every_ms()`, `cyw_wait_ms()`, `cyw_wait_us()`, `cyw_cycles()`), the three pins and all registers. The functions of `math.h` and `string.h` work too. No `malloc()`, no `sprintf()`, no operating system, and `float` is calculated in software.
- `cyw_timer(us, handler)` calls a function at regular times, even while `cyw_loop()` works. With it `cyw_sleep()` can stop the CPU until the next tick, and `cyw_sleep_until(condition)` until an interrupt has made something true. The time goes on meanwhile. How much power that saves is not measured. `cyw_irq()` is for other interrupts.
- `cyw_dma_start(channel, to, from, bytes)` copies while the CPU does something else, `cyw_dma_busy()` says if it still runs. On the first processor it takes about six times as long as `memcpy()`, but costs almost no time of the CPU. On the second one it is the fastest way to the shared memory.
- The ROM of the first processor has CRC32, MD5, SHA-1, SHA-256 and AES. They are about a third slower than good C code, but cost no memory: `#include "rom.h"` and `CYW_ROM(ROM_CRC32, (uint32_t)data, bytes, ~0u)`. Their arguments are in [docs/registers.md](docs/registers.md#rom-functions), an example is `rom_crypto()` in [tests/api/calls.c](tests/api/calls.c).
- For the 512 KB just declare a big array. The program with its variables can have up to 505 KB. If it is more, the linker says by how much. `cyw_run()` always starts with fresh variables, so copy out what should survive.

## Between the two sides

The build reads `chip.c` and makes `chip.h` for the Pico, with a C function for everything below. The functions return `CYW_OK` (0) or an error, `cyw_strerror()` has the text. `chip` is the name from `cyw_add_program()`.

| in `chip.c` | on the Pico |
|---|---|
| `CYW_CALL(int, sum, int a, int b)` | `chip_sum(1, 2, &result)` |
| `CYW_CALL(void, get, const question_t *q, answer_t *a)` | `chip_get(&q, &a)` |
| `CYW_CALL(int, mean, const int16_t samples[256])` | `chip_mean(samples, &result)` |
| `CYW_SHARED(uint32_t, count) = 5;` | `chip_read_count(&n)`, `chip_write_count(n)` |
| `CYW_SHARED(uint16_t, table[100]);` | `chip_read_table(first, how_many, to)`, `chip_write_table(first, how_many, from)` |
| `CYW_QUEUE(line_t, lines, 8);` and `cyw_push(lines, &line);` | `int n = chip_pop_lines(to, most)`, `chip_lost_lines(&n)` |

- A function has up to 4 arguments: integers up to 32 bits, `bool`, `float`, structures and arrays. Structures and arrays are copied. With `const` they go to the chip. Without it they come back, so write all of it. Pass `NULL` on the Pico for a result you do not need.
- Put your own types and array sizes in a header, include it in `chip.c`, and name it after `HEADERS`. `chip.h` then includes it for the Pico:
  ```cmake
  cyw_add_program(chip SOURCES chip.c HEADERS types.h)
  ```
- Call the library from one core of the Pico and not from interrupts, it has no locks.
- A call takes about 70 us and reading a small variable 12 us (Pico 2 W), next to Wi-Fi a call takes about 250 us. For many small results use a queue or an array.
- Reading a variable does not stop the program, so a structure can be half old and half new. If its parts belong together, let a `CYW_CALL()` return it, as `cyw_loop()` stands still meanwhile. Interrupts go on: `cyw_timer()`, `cyw_irq()` and `cyw_wifi_on_packet()`. If one of them writes the structure, copy it between `cyw_lock()` and `cyw_unlock()`. A queue always gives whole items. `chip_pop_lines()` returns how many it took, 0 if there is nothing, or an error below 0. If the queue is full, `cyw_push()` returns false and the new item is lost.
- Every function also comes in two parts, so the Pico can work in between:
  ```c
  chip_get_start(&q);
  while (!cyw_ready(&chip))
      draw();
  int error = chip_get_wait(&a);
  ```
  `chip_get_start()` returns an error if the chip is still busy. Each `_wait` belongs to the `_start` of the same function.
- Write `CYW_SHARED(volatile bool, stop)` if a function in the chip waits for the Pico to change it.

The rest is in [include/cyw/host.h](include/cyw/host.h):

| | |
|---|---|
| `cyw_run(&chip)`, `cyw_stop(&chip)` | starts and ends the program |
| `cyw_set_timeout(&chip, 5000)` | how long the functions wait for the chip, 1000 ms at first |
| `cyw_wait(&chip, 20000)` | after `_start`: waits with a limit of its own |
| `cyw_print_log()` | what the programs printed, and where they crashed; call it now and then |
| `cyw_check(error)` | stays here and repeats the reason if something went wrong |
| `cyw_bus_error()` | after your own `cyw_r32()`, `cyw_read()` and so on: did the chip answer |
| `cyw_wifi_set_mhz(192)`, `cyw_bt_set_mhz(120)` | faster processors than 96 and 48 MHz, before `cyw_run()` |
| `cyw_up()`, `cyw_down()` | switches the chip off and on; switches it off |
| `cyw_pin_out(CYW_LED, true)`, `cyw_pin_in(CYW_USB_POWER)` | the LED and the two other pins of the chip from the Pico, when the chip is on; not with `cyw_wifi` |

The higher clocks are overclocking. 192 and 120 MHz worked on the two boards tested, at room temperature. The Bluetooth CPU can also change its clock while its program runs, but above 48 MHz `cyw_dma_start()` returns false; a new clock for the Wi-Fi CPU restarts the chip. Above 96 MHz the radio is a bit less clean, which only matters for fast Wi-Fi rates.

### If it goes wrong

- **"the program crashed"**: call `cyw_print_log()`. The line can be one off, the compiler moves code around, and small functions can be missing among the callers. Then `cyw_run()` starts the program again.
- A null pointer (addresses 0 to 0x7f) and a full stack also count as a crash. They are noticed just after the line that did it. A big local array can jump over the guard at the end of the stack.
- **"no answer in time"**: the function takes longer than `cyw_set_timeout()` allows, `cyw_loop()` does not return, or the CPU hangs. That happens after a write to most addresses where nothing lives, and nobody can say on which line; a `printf()` in front of the suspect helps. If it was only slow, you can wait again; until it ends, other calls return "the program still works on the call before".
- **"the chip does not answer on the bus any more"**: every read gives an old value now. The usual cause is one access of the Pico to a part of the chip that is still in reset, such as the MAC before `cyw_radio_start()`. Only `cyw_up()` helps, next to Wi-Fi `cyw43_arch_deinit()` and `cyw43_arch_init()`. An address where nothing lives is not noticed.
- `cyw_run()` brings back a program that hangs, but not after it touched the MAC, PHY or radio registers before `cyw_radio_start()`. `cyw_up()` cures everything: it switches the power off and on, which takes 0.08 s. Then load all programs again.

## The second processor

It is meant for Bluetooth. Add `BT`, and the same source is built for it:

```cmake
cyw_add_program(wifi SOURCES work.c)
cyw_add_program(bt SOURCES work.c BT)
```
```c
cyw_check(cyw_run(&wifi));
cyw_check(cyw_run(&bt));                        // both run now
wifi_primes_start(0, 1000);
bt_primes_start(1000, 2000);
wifi_primes_wait(&a);
bt_primes_wait(&b);
```

`examples/two_cpus` counts primes on both: 0.36 s, one core of the RP2040 at 125 MHz takes 0.78 to 0.80 s for the same.

- It takes one program after each `cyw_up()`.
- It has 128 KB for the program and 32 KB more in the section `.ram2`. It also sees the 512 KB of the first one. To share an array, let the first program own it as `CYW_SHARED(uint32_t, shared[1000])`, pass its address to a function of the second one, `bt_fill(wifi_shared, 1000)`, and use `CYW_WIFI_RAM(address)` there.
- That shared memory is slow for it: a read in a loop takes 16 cycles at 48 MHz, the first processor needs 8 at 96 MHz. So it is good for calculations, not for going through big arrays. Read whole 32-bit words, and copy what you need more than once.
- The Pico must not read its own RAM while it works, that gives old data or stops the bus. So `CYW_SHARED()`, `CYW_QUEUE()`, structures and arrays are not for `BT`; the build tells you.
- Do not switch its interrupts off (`cpsid i`), others then wait for its memory.
- `cyw_bt_random()` is a hardware random number generator, not checked for cryptography.

## Bluetooth next to your program

The second processor can run its official firmware instead. The Pico then has normal Bluetooth, classic and LE, and the first processor with its 512 KB is still yours.

```c
CYW_HCI_BUFFER(hci);                            // in chip.c: 8 KB for the packets
```
```c
cyw_check(cyw_run(&chip));
cyw_btstack_init(&context, chip_hci);           // from here on BTstack as usual
hci_power_control(HCI_POWER_ON);
```
```cmake
target_link_libraries(my_project cyw_btstack pico_btstack_ble pico_btstack_classic pico_async_context_poll chip)
```

In `examples/bluetooth` the first processor watches the 13 Wi-Fi channels, and the Pico offers the result over LE (try nRF Connect) and over classic (pair it and open its serial port). Without BTstack, link `cyw_bluetooth` and use `cyw_hci_send()` and `cyw_hci_recv()` from [cyw/bluetooth.h](include/cyw/bluetooth.h).

### Your own packets on the Bluetooth radio

With the firmware running, the Bluetooth radio can also carry packets that are not Bluetooth: 1 Mb/s GFSK on a frequency and with an access address of your choice, up to 250 bytes, with a CRC. Two Picos talk this way without pairing and without a Bluetooth stack.

```c
cyw_check(cyw_up());
cyw_check(cyw_bt_firmware(0x70000));
cyw_check(cyw_bt_air_send(2460, 0x5a3c9617, "hello", 5));    // on one Pico: repeated until the next call
```
```c
cyw_check(cyw_bt_air_listen(2460, 0x5a3c9617));              // on the other
int n = cyw_bt_air_recv(text, sizeof text);                  // length, or CYW_E_TIMEOUT: nothing new
```

A message is repeated 1600 times a second up to 36 bytes and 800 times at 60 (longer ones were not counted) until you send the next one or stop, and the receiver returns each message once. The radio sends or listens, not both; the power is fixed. `examples/bt_air` is a chat between two Picos over their USB serial ports. From a PC the same is `c.bt_air_send()`, `c.bt_air_listen()` and `c.bt_air_recv()` in `python/cyw.py`. The functions are in [cyw/bluetooth.h](include/cyw/bluetooth.h), with `cyw_bluetooth`, not together with BTstack.

The same radio sends and hears ordinary Bluetooth LE advertisements, also without a stack: `cyw_bt_adv_send()`, `cyw_bt_adv_listen()` and `cyw_bt_adv_recv()`. `examples/bt_adv` is a beacon that a phone or a PC shows as `cyw43-fun`, and it lists the devices it hears. It cannot connect; for that use BTstack.

- The firmware comes from your copy of pico-sdk. BTstack is its submodule `lib/btstack` and has its own licence.
- The antenna is shared. After `cyw_radio_start()` Wi-Fi has it, and then Bluetooth receives but **nobody hears it**. Give it back with `cyw_radio_antenna(false)` and take it only for short moments.
- Call the library from the same place as BTstack, it has no locks.
- If a PC does not connect over classic Bluetooth, let the board listen more often, see `gap_set_page_scan_activity()` in the example.

## Next to Wi-Fi

With `WIFI` your program runs beside the normal Wi-Fi firmware, in the time and memory that it leaves over. The Pico uses `pico_cyw43_arch` and lwIP as always.

```cmake
cyw_add_program(chip SOURCES chip.c WIFI STACK 4096)
target_link_libraries(my_project cyw_wifi pico_cyw43_arch_lwip_threadsafe_background chip)   # not cyw_host
```
```c
cyw43_arch_init();
cyw43_arch_enable_sta_mode();                   // switches the chip on
cyw_check(cyw_run(&chip));                      // then, before or after joining a network
```

Calls, shared variables, queues, `printf()`, `cyw_timer()` and the crash report work as described above. A crash ends only your program, Wi-Fi goes on. New are the packets:

```c
bool cyw_wifi_on_packet(const uint8_t *frame, uint32_t bytes) {   // every received Ethernet frame, before the Pico gets it
    ...                                                      // true = mine, the Pico does not see it
}
cyw_wifi_send_packet(frame, bytes);
```

So the chip can answer the network while the Pico is busy or stopped. `tests/beside` does that for UDP port 7777.

- `cyw_wifi_on_packet()` and the handler of `cyw_timer()` run in an interrupt. Be quick there; a crash there takes Wi-Fi down as well.
- `cyw_loop()` should end with `cyw_sleep()`. Packets, calls and the timer wake it.
- A program that never comes back from a call cannot be stopped. `cyw_run()` then returns an error until you do `cyw43_arch_deinit()` and `cyw43_arch_init()`.
- Start a large program early, before or right after joining, and leave it there: later the free memory can be in smaller pieces. The firmware keeps 56 KB, with less `cyw_run()` says that the program is too big. `cyw_stack_left()` tells you how much of the stack was never used.
- During the build a small loader goes into a copy of the firmware from your pico-sdk. Only version 7.95.49 is supported, another one stops the build. Do not publish the build folder, the firmware has its own licence.
- Not together with Bluetooth, the radio, `cyw_irq()` or `cyw_up()`.

## Libraries of others

`cyw_add_library()` compiles any C sources for the chip, and `LIBRARIES` links them to your program:

```cmake
cyw_add_library(chip_lwip SOURCES ${lwip_sources} INCLUDES chip ${PICO_SDK_PATH}/lib/lwip/src/include OPTIONS -Os)
cyw_add_program(chip SOURCES chip.c WIFI STACK 9000 LIBRARIES chip_lwip)
```

**`examples/tls`** is built like this from lwIP, [BearSSL](https://www.bearssl.org) and [micro-ecc](https://github.com/kmackay/micro-ecc). The Pico gives the chip a host name and exchanges plain text with it. The chip does DNS, TCP, TLS 1.2 and the check of the certificate, next to its Wi-Fi firmware. The program for the Pico gets web pages; the commands are at the top of `main.c`. For your own project take `tunnel.h`, it fits everything that runs over TLS.

- Two connections at a time. A new one to api.open-meteo.com takes 0.6 s, the next one goes on with the old session and takes 0.1 s. Data come with 230 to 460 KB/s, it depends on the cipher (measured on a PicoPad).
- It needs about 171 KB of the chip, 70 KB stay free for the firmware.
- The Pico holds the roots that it trusts in `roots.h`, 10 of them. `roots.py` makes it, add yours there.
- BearSSL does TLS and checks the certificates, micro-ecc has the elliptic curves. The example adds its own faster check of RSA signatures, SHA-256 and AES from the ROM of the chip, and the seed for the keys from the oscillator of the Pico. The dates of certificates are checked with the time from SNTP; without it the example gets no pages.
- Only connections to a server, no TLS 1.3. It uses the ports 40000 to 40999 of the common IP address.
- It is only built with `-DBEARSSL_PATH=/path/to/BearSSL -DMICRO_ECC_PATH=/path/to/micro-ecc`. Tested with the commits 7bea48e and 13d27b5.

## The radio

`cyw_add_program(chip SOURCES chip.c RADIO)` adds [chip/cyw_radio.h](chip/cyw_radio.h), where every function is described:

- `cyw_radio_temperature()`: the temperature of the chip from its own sensor, in degrees Celsius. With the Wi-Fi firmware of pico-sdk the same number is the variable `phy_tempsense`, read with `cyw43_ioctl()` while the radio is on.
- `cyw_radio_iq_fix()`: the receiver shows every signal once more on the other side of the tuned frequency, about 38 to 40 dB weaker. A pair of numbers found for the board takes it to 50 dB or more (two boards measured, with the carrier of the Bluetooth radio of a second board as the signal). For recordings and spectra; reading frames does not need it.
- Tuning from 2390 to 2500 MHz, gain by hand or automatic, a narrow filter for signals up to about 2 MHz wide, signal strength. With the narrow filter `cyw_radio_dbm()` turns it into dBm, from -100 to about -60. The zero of that scale comes from the noise of the receiver and not from a calibrated source, so it can be 5 dB off; differences were right within 1 dB.
- `cyw_radio_capture()` records 410 us at 20 MS/s and can stop at an event such as the start of a Wi-Fi frame.
- `cyw_radio_listen()` lets a ring of 205 us run at 40 MS/s without a break. Your program reads what it needs meanwhile, also at 160 MHz only a part of it.
- `cyw_radio_play_...()` transmits your own samples at 40 MS/s, about -4 to 10 dBm (measured on one board). From pieces of 1 us the CPU can put together a signal of any length.
- Long Wi-Fi frames can go straight into the RAM of the chip: [chip/cyw_rx.h](chip/cyw_rx.h) switches the DMA of the receiver on. Without it only the first 512 bytes of a frame can be read. It is a building block and not a Wi-Fi driver, `tests/rx.c` shows how to use it. In a test network all 2683 frames of 600 to 1500 bytes at 24 Mb/s arrived, 1216 at a Pico W and 1467 at a Pico 2 W; two of them had a wrong checksum.
- The AES of WPA2 is done by the MAC while the frame is on air: [chip/cyw_ccmp.h](chip/cyw_ccmp.h) decrypts long frames on their way to the RAM and encrypts what is sent. It is known right at the end of a frame if it was good, so it can be acknowledged in time at 96 MHz too. `examples/wifi_bare` uses it.

**The PSM.** The MAC has a small processor of its own, and `PSM` runs your program there too:

```cmake
cyw_add_program(chip SOURCES chip.c RADIO PSM peak.psm)
```

It is a 16-bit one with its own assembler language, and it reads samples three times as fast as the CPU does. So it can look at the radio all the time while the CPU does something else, or change what is sent at an exact moment. [chip/cyw_psm.h](chip/cyw_psm.h) loads, starts, pauses and stops it, [docs/psm.md](docs/psm.md) describes the processor. `examples/psm` shows how strong the strongest moment of every 100 ms was, from about 4 million looks a second at 96 MHz.

Good to know:

- What you send, where, how strong and how long has to be allowed in your country, and that is up to you. The library only refuses a carrier outside 2400 to 2483 MHz. This is not a certified transmitter: the spectrum was only compared with an ESP32-C5 and looked at with another Pico W.
- The memory of the samples is shared, so it is either receiving or transmitting. Changing takes some 10 to 50 us.
- With the narrow filter the input always works at its full gain, the steps only change the numbers after it. A strong sender close by is too much for it at every step: 0 dBm from the next board on the table was.
- `cyw_radio_start()` calls functions in the ROM of the chip. It checks a fingerprint of the ROM first and refuses another one. The channel table is cut out of the Wi-Fi firmware in your copy of pico-sdk during the build.

Everything about a protocol is in the examples, not in the library. All but the two of ESP-NOW, `wifi_bare` and `psm` run the Wi-Fi CPU at 160 MHz, which is overclocking:

- **`examples/espnow`**: ESP-NOW, the short messages of ESP32 boards without a network, on a Pico W. It needs nothing of this library and no change of the chip: the normal Wi-Fi firmware of pico-sdk can send and receive these frames, and it acknowledges them by itself. It also works while the Pico is in a Wi-Fi network; then the ESP32 has to be on the channel of that network. Not encrypted, up to 250 bytes. For your own project take `espnow.c` and `espnow.h`, and the line with `--wrap` from `CMakeLists.txt`. The commands of the example are at the top of `main.c`; it starts on channel 1, as ESP32 boards do. Tested on a Pico 2 W against ESP-NOW of ESP-IDF on an ESP32-C6, channel 6: 120 of 120 messages arrived and were acknowledged in each direction, in a network and with a ping running at the same time. At -90 dBm some acknowledgements were lost. Messages to everybody are never repeated: 2 to 16 of 100 did not arrive. On a Pico W it was only built.
- **`examples/espnow_bare`**: the same ESP-NOW without the firmware of the Wi-Fi chip and without microcode of its maker. `wlan.c` is all of it: it reads Wi-Fi frames of 1 to 54 Mb/s, acknowledges those for us 10 us after their end, waits for a free channel, sends at 1 Mb/s and repeats. It encrypts with the PMK and LMK of ESP-NOW if you set them. The rest of the memory of the chip is yours, and no overclocking is needed. There is no access point in it, and it does not run next to normal Wi-Fi; `examples/espnow` does. Its address is made from the number of the flash. Take `wlan.c` and `frame.h` for frames of your own. Tested on a Pico W and a Pico 2 W, channel 6, against ESP-NOW of ESP-IDF on an ESP32-C6 and between the two Picos: 890 of 890 messages at 1 Mb/s were acknowledged, and 20 bytes with their acknowledgement take 1.3 ms. Encrypted messages went both ways with the ESP32-C6, 180 of 180. As on the ESP32, an old message that somebody sends again is not noticed. At 54 Mb/s a Pico W received 240 of 240 messages that were sent only once, from an ESP32-C6 set to 5 or 8 dBm. From 11 dBm on that board distorts its own signal: 147 of 160 at 11 dBm, 19 of 160 at 14, none at 17.
- **`examples/wifi_bare`**: a Wi-Fi client without the firmware of the Wi-Fi chip and without microcode of its maker. It finds your WPA2 network, joins, gets an address and downloads a page over HTTP. `wmac.c` runs in the chip: frames, acknowledgements, repeating, encryption. `wifi.c` joins and connects it to lwIP, and `wpa.c` makes the keys with the Mbed TLS of pico-sdk; both run in the Pico. No overclocking is needed. Type the name of the network and the password on USB, the commands are at the top of `main.c`; they stay in the RAM only. What it cannot do: open networks, WPA3, networks that insist on protected management frames, 802.11n, saving power, being an access point. It is an experiment that shows how Wi-Fi works, for a product take the driver of pico-sdk. Tested on channel 6 on a Pico W and a Pico 2 W, with the other one as the access point (firmware of pico-sdk): 1 MB in 1.3 to 1.5 s, which is about 5.5 to 6 Mb/s, and a wrong password is refused. In six minutes at full load the Pico 2 W got 30 of 30 pages with the right content and 12000 of 12000 pings, and 27 of the 37140 frames for it had to be repeated. At a home router (channel 1, -62 dBm) a Pico 2 W ran for 3 hours and 50 minutes without losing the network: 46 of 46 downloads of 1 MB from the internet were right, most took 1.4 s, and 55186 of 55200 pings came back. It also joined access points of an ESP32-S3 and an ESP32-C6. The second one changed the key for the frames to everybody every minute, and both boards followed all four times. A PC checked the keys and the refusal of forged and repeated messages. As with every WPA2 client without protected management frames, somebody nearby can throw it out of the network with forged frames, but not read or change the data. How it works for weeks or with other routers is not known. It needs the submodule `lib/mbedtls` of pico-sdk, or `PICO_MBEDTLS_PATH`; without it the example is left out.
- **`examples/ieee802154`**: the radio of Thread and Zigbee in the chip. It receives, answers frames for its own address after 192 us, waits for a free channel, sends and repeats. The program for the Pico shows what it hears on USB and sends text to another board; the commands are at the top of `main.c`. Take `radio.c`, `frame.h`, `mac.py` and `radio.cmake` for your own project. It has no encryption, that belongs to the layers above. The PSM looks for the start of frames and sends them (`mac.py`), here and in the examples `sniffer`, `thread`, `zigbee` and `matter`. With `-DRADIO_PSM=OFF` the CPU of the chip does that too, and the program is 11 KB smaller. With the PSM the CPU misses less, because it no longer runs after noise: from an ESP32-C5 on the same table, near and with a weak antenna, 4 of 2358 frames were lost instead of 38 of 2362. In a Thread network with much traffic in both directions 3.5 % of the frames it sent had to be repeated instead of 7.0 %, and 1.2 % of those it received instead of 3.3 %. The rest are mostly collisions: with time between the messages it was 0 of 1400. Next to a neighbour much stronger than the frames both ways lose about the same. Those numbers are from a Pico W; on a Pico 2 W it was 4 of 790 frames instead of 36. Thread and Zigbee were tested with it on both boards. Matter was only tested as a Thread device: it joined and answered pings, but no controller has added it since the PSM is in use.
- **`examples/sniffer`**: a sniffer of Thread and Zigbee for [Wireshark](https://www.wireshark.org), with the same radio. `python examples/sniffer/wireshark.py PORT CHANNEL` starts Wireshark and shows the frames as they come; with `-w file.pcap` it writes a file. It needs `pyserial`. Every frame has its channel, its strength in dBm and its time in microseconds, and acknowledgements are there too. Frames with a wrong checksum are left out and only counted, and so are those the chip gave up because it was too slow. Both counts are mostly noise that looked like the start of a frame: next to an ESP32-C6 that listened on the same channel, the Pico 2 W missed 50 of the 1826 frames the C6 heard (2.7 %), at most 15 of the 231 given up can have been among them, and it heard 119 that the C6 missed. The board never sends. Thread and Zigbee encrypt, so Wireshark shows only the headers until you give it the key of your network. Tested on a Pico 2 W with Wireshark 4.6.0: 1130 frames of a Thread network in 45 s, all read by Wireshark, none lost on the way to the PC, and an acknowledgement begins 194 us after the end of its frame (the standard says 192).
- **`examples/sniffer_dual`**: a sniffer for two channels at the same time, 10 MHz apart, such as 15 and 17 or 20 and 22. `python examples/sniffer_dual/wireshark.py PORT 20` shows channels 20 and 22 together in Wireshark, in the right order and with one clock; the filter `wpan-tap.ch_num == 22` shows one of them. The radio is tuned to the middle, the PSM takes the samples apart into both channels (`split.py`), and the CPU of the chip reads them by turns (`radio.c`). With an ESP32-C5 and an ESP32-C6 sending on both channels without a pause, a Pico 2 W lost 5 of 1739 frames, though most of them overlapped one on the other channel. Other signals nearby disturb it more than `examples/sniffer`: a PicoPad (Pico W) lost 7 % of the frames on one channel where the other sniffer lost 1 %. For one channel use that one. A frame 39 dB weaker than one on the other channel at the same time is lost, 24 dB did no harm.
- **`examples/thread`**: a Thread device with [OpenThread](https://github.com/openthread/openthread). OpenThread runs in the Pico and uses the radio above. It joins a network you already have, as Thread 1.1, is never a router, and comes back by itself after a reset. Encryption and keys are the work of OpenThread and its Mbed TLS, both unchanged. The example adds the radio, the storage in the flash and the random numbers, which are made from the noise of the receiver and the oscillator of the Pico with SHA-256. The network and its key stay in the flash as plain data, even when you flash another program, until you type `factoryreset`. Like the whole library it is meant for experiments and learning. It is only built if you say where OpenThread is: `-DOPENTHREAD_PATH=/path/to/openthread`. Tested with its commit b678a4f63 and the submodule `third_party/mbedtls/repo`.
- **`examples/zigbee`**: a Zigbee light, the LED of the board, with [avr-zigbee](https://github.com/dantudose/avr-zigbee) on the same radio. It joins the coordinator you already have and can be switched from both sides. It is an end device that always listens, and comes back by itself after a reset. It stays on the channel where it joined. `j` with another channel only gives up the network it has when it finds an open one there. The LED blinks when the coordinator asks the light to identify itself. Encryption is the work of avr-zigbee. The network and its key stay in the flash as plain data until you type `l`, which erases them. Tested with Zigbee2MQTT 2.14.4 and an ESP32-C6 as its adapter ([esp-coordinator](https://github.com/tostmann/esp-coordinator) 1.5.83): pairing, switching from both sides, identify, binding, reporting, and coming back after a restart of the board and after 40 s without the coordinator. Zigbee2MQTT calls the light "not supported", but makes a definition for it by itself. Not tested with ZHA or an adapter of another maker. It is only built if you say where avr-zigbee is: `-DAVR_ZIGBEE_PATH=/path/to/avr-zigbee`, commit c447804.
- **`examples/matter`**: a Matter light on Thread, the LED of the board, with [matter-c](https://github.com/esp-dev/matter-c) on top of the Thread example. Home Assistant or another controller adds it with the code 2333-171-2339 and switches it. Type the Thread network on USB first, as in `examples/thread`; adding over Bluetooth is not there. The board can be added in the first 15 minutes after its start (restart it for another 15), and remembers its controllers in the flash. Tested on a Pico W and a Pico 2 W with Home Assistant 2026.8.1 (Matter server with SDK 2025.7.0) and with a controller made of matter.js 0.18.2: adding takes 9 to 19 s, a command 40 to 110 ms, and the board is back by itself after a restart; the first command after a restart took 13 s. Adding with an iPhone through the app of Home Assistant did not work, and the reason is not known. Apple Home and Google Home were not tried. It takes about 600 KB of flash, 71 KB of heap when idle and 105 KB while it is added. Good to know:
  - Every board has the same code, the same PIN (20202021) and the same key: the public development identity of the Matter SDK (test vendor FFF1). A controller must be set to accept test devices; Home Assistant is.
  - matter-c is young and not certified, and its light is a colour light: the controller shows brightness and colour, the LED only knows on and off.
  - matter-c has no Thread yet. `matter-c.patch` adds it (the clusters Network Commissioning and Thread Network Diagnostics) and repairs one error: `git -C matter-c apply matter-c.patch` on its commit 02d521e. The patch and `identity.h` are under Apache-2.0 like their sources, see `examples/matter/LICENSE-Apache-2.0.txt`.
  - It is a project of its own, the build is at the top of its `CMakeLists.txt`.
- **`examples/sdr`**: a receiver for SDR programs, 250 000 samples a second without a gap. Start `python examples/sdr/rtl_tcp.py PORT`, and choose the source RTL-TCP at 127.0.0.1 in SDR++, GNU Radio or others. Two boards on one USB hub lose samples, as one takes half of what USB can carry.

## Look around from Python

Flash `examples/monitor` and install `pyserial` and `numpy`. Then a PC can read and write everything in the chip:

```python
from cyw import Chip                            # python/cyw.py
c = Chip("COM5"); c.up(96)
hex(c.r32("CC_CHIP_ID"))                        # registers by name or by address
c.radio(); c.tune(2437); c.gain(24)
c.temperature()                                 # of the chip, degrees Celsius
c.iq_fix(4, 26)                                 # less of the mirror image, a pair for each board: cyw_radio.h
iq = c.capture()                                # 8192 complex samples, 410 us
c.capture(event=26)                             # stops at the start of a Wi-Fi frame
c.get("PHY_GAIN_DIG.STEP")
```

It also runs your programs, without a program for the Pico and without CMake. Build one with `python tools/chip_build.py blink.c`:

```python
p = c.load("blink.bin")                         # or c.bt_load() for one built with --bt
p.blink(100)                                    # crashes are reported here too
print(p.log())
p.read("table")                                 # a global variable as bytes; also p.write("table", data)
p.pop("lines")                                  # what waits in a queue
```

`chip_build.py` makes `blink.bin` and `blink.json`. Keep them together, the names and lines are in the second one. After `c.load()` the monitor is gone, so registers of the radio and `c.capture()` come back with `c.up()`.

## Examples and files

Build the examples: `cmake -S examples -B build -G Ninja -DPICO_BOARD=pico_w`, then `cmake --build build`. They need `PICO_SDK_PATH`.

| | |
|---|---|
| `examples/led`, `espnow`, `espnow_bare`, `wifi_bare`, `two_cpus`, `bluetooth`, `bt_air`, `bt_adv`, `tls`, `monitor`, `psm`, `ieee802154`, `sniffer`, `sniffer_dual`, `thread`, `zigbee`, `matter`, `sdr` | described above |
| `include/cyw/`, `host/` | the Pico side |
| `chip/` | the chip side |
| `docs/registers.md` | what is known about the registers, and how sure each entry is |
| `docs/psm.md` | the processor inside the MAC and its language; the assembler is `tools/psm.py` |
| `regs/` | the same as tables; `tools/gen_regs.py` makes the headers and the document |
| `template/` | what `new_project.py` copies |
| `tests/board.py` | checks a board that runs the monitor, about a minute |
| `tests/air.py` | checks the radio with two boards that run the monitor: each sends short tones, the other one listens |
| `tests/psm.py` | checks the assembler, and with a board that runs the monitor the PSM |
| `tests/beside.py` | checks a program next to Wi-Fi, with `tests/beside` on the board |
| `tests/api`, `tests/host_log` | checks everything between the two sides; `host_log` prints the result on USB |
| `tests/bt.py` | connects from a Windows PC to `examples/bluetooth` or `tests/bt_echo` |

The memory of the first processor: vectors at 0, the mailbox at 0xc0, 0x100 to 0x3ff belongs to the ROM, your program from 0x400, the stack below 0x7f7c0, above it what the programs print and the mailbox of the second processor.

## Licence

MIT, see [LICENSE](LICENSE). Three files on the Pico side follow code of pico-sdk and also keep its licence, see [LICENSE-pico-sdk.txt](LICENSE-pico-sdk.txt). In `examples/matter` the patch for matter-c and `identity.h` are Apache-2.0, see [LICENSE-Apache-2.0.txt](examples/matter/LICENSE-Apache-2.0.txt).

There is no firmware of the vendor here. The build takes it from your copy of pico-sdk, and it ends up in your UF2 file. It has its own licence, and with `WIFI` it is changed there. Think of that before you give such a UF2 file to others.

The name is a nod to [ch32fun](https://github.com/cnlohr/ch32fun).
