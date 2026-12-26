# ESP-NOW with the normal Wi-Fi firmware

ESP-NOW, the short messages of ESP32 boards without a network, on a Pico W. It needs nothing of this library and no change of the chip: the normal Wi-Fi firmware of pico-sdk can send and receive these frames, and it acknowledges them by itself.

It also works while the Pico is in a Wi-Fi network; then the ESP32 has to be on the channel of that network. Not encrypted, up to 250 bytes.

## Using it

For your own project take `espnow.c` and `espnow.h`, and the line with `--wrap` from `CMakeLists.txt`. The commands of the example are at the top of `main.c`; it starts on channel 1, as ESP32 boards do.

## Tested

On a Pico 2 W against ESP-NOW of ESP-IDF on an ESP32-C6, channel 6: 120 of 120 messages arrived and were acknowledged in each direction, in a network and with a ping running at the same time. At -90 dBm some acknowledgements were lost. Messages to everybody are never repeated: 2 to 16 of 100 did not arrive. On a Pico W it was only built.
