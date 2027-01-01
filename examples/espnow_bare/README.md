# ESP-NOW without vendor firmware

ESP-NOW with neither the vendor firmware nor its microcode. `wlan.c` implements the Wi-Fi part: it receives frames at 1 to 54 Mb/s, acknowledges them after 10 us, waits for a free channel with random backoff, transmits at 1 Mb/s and retries.

Encryption with the ESP-NOW PMK and LMK is optional. The remaining chip memory is free for your code, and no overclocking is needed.

It cannot run alongside normal Wi-Fi (use `examples/espnow` for that) and has no access point mode. The MAC address is derived from the unique board ID.

## Usage

Copy `wlan.c`, `frame.h`, `espnow.c` and `bare.h` from this folder and `espnow.h` from `examples/espnow`. `wlan.c` passes only ESP-NOW frames up to 320 bytes to the Pico. For other Wi-Fi frames, up to 1552 bytes, start from `examples/wifi_bare/wmac.c`.

## Test results

Tested on a Pico W and a Pico 2 W, with each other and with ESP-NOW from ESP-IDF on an ESP32-C6:

- All acknowledged messages arrived, with and without encryption, also when two boards send to each other at full speed. A 20-byte message with its acknowledgement takes 1.3 ms, plus the random backoff when it directly follows another one.
- Reception works up to 54 Mb/s. At this rate the sender should not use full power: the ESP32-C6 distorts its own signal above about 8 dBm.
- As on the ESP32, replayed messages are not detected.
