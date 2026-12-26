# ESP-NOW without the firmware of the chip

ESP-NOW, the short messages of ESP32 boards without a network, without the firmware of the Wi-Fi chip and without microcode of its maker. `wlan.c` is all of it: it reads Wi-Fi frames of 1 to 54 Mb/s, acknowledges those for us 10 us after their end, waits for a free channel, sends at 1 Mb/s and repeats.

It encrypts with the PMK and LMK of ESP-NOW if you set them. The rest of the memory of the chip is yours, and no overclocking is needed.

There is no access point in it, and it does not run next to normal Wi-Fi; `examples/espnow` does. Its address is made from the number of the flash.

For ESP-NOW in your own project take `wlan.c`, `frame.h`, `espnow.c` and `bare.h` from here and `espnow.h` from `examples/espnow`. `wlan.c` hands only the frames of ESP-NOW to the Pico, up to 320 bytes. For other Wi-Fi frames start from `examples/wifi_bare/wmac.c`, which gets long frames too, up to 1552 bytes.

## Tested

On a Pico W and a Pico 2 W, channel 6, against ESP-NOW of ESP-IDF on an ESP32-C6 and between the two Picos: 890 of 890 messages at 1 Mb/s were acknowledged, and 20 bytes with their acknowledgement take 1.3 ms. Encrypted messages went both ways with the ESP32-C6, 180 of 180. As on the ESP32, an old message that somebody sends again is not noticed.

At 54 Mb/s a Pico W received 240 of 240 messages that were sent only once, from an ESP32-C6 set to 5 or 8 dBm. From 11 dBm on that board distorts its own signal: 147 of 160 at 11 dBm, 19 of 160 at 14, none at 17.
