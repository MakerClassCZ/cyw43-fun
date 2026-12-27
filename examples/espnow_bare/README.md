# ESP-NOW without vendor firmware

ESP-NOW with neither the vendor firmware nor its microcode. `wlan.c` implements the Wi-Fi part: it receives frames at 1 to 54 Mb/s, acknowledges them after 10 us, waits for a free channel with random backoff, transmits at 1 Mb/s and retries.

Encryption with the ESP-NOW PMK and LMK is optional. The remaining chip memory is free for your code, and no overclocking is needed.

It cannot run alongside normal Wi-Fi (use `examples/espnow` for that) and has no access point mode. The MAC address is derived from the unique board ID.

## Usage

Copy `wlan.c`, `frame.h`, `espnow.c` and `bare.h` from this folder and `espnow.h` from `examples/espnow`. `wlan.c` passes only ESP-NOW frames up to 320 bytes to the Pico. For other Wi-Fi frames, up to 1552 bytes, start from `examples/wifi_bare/wmac.c`.

## Test results

Random backoff was added after the measurements listed below. Two Pico W boards sending to each other at full speed lost no message and 5 to 8% of transmissions had to be repeated. Before, up to 16 of 17 messages of one board were lost. Messages sent one right after the other are about 15% slower; after a pause of 0.4 ms or more there is nothing left to wait for.

Pico W and Pico 2 W on channel 6, against ESP-NOW from ESP-IDF on an ESP32-C6 and against each other:

- 890 of 890 messages at 1 Mb/s were acknowledged. A 20-byte message with its acknowledgement takes 1.3 ms.
- 180 of 180 encrypted messages were exchanged with the ESP32-C6. As on the ESP32, replayed messages are not detected.
- At 54 Mb/s without retries, a Pico W received 240 of 240 messages from an ESP32-C6 set to 5 or 8 dBm. At higher power that board distorts its own signal: 147 of 160 were received at 11 dBm, 19 of 160 at 14 dBm and none at 17 dBm.
