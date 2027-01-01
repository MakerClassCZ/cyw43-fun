# ESP-NOW with the standard Wi-Fi firmware

ESP-NOW on a Pico W, compatible with ESP32 boards. The Wi-Fi firmware in pico-sdk can already send, receive and acknowledge these frames, so this example needs neither cyw43-fun nor any change to the chip.

It also works while the Pico is connected to a Wi-Fi network; the ESP32 must then use the channel of that network. Messages are up to 250 bytes and unencrypted.

## Usage

Copy `espnow.c`, `espnow.h` and the `--wrap` line from `CMakeLists.txt` into your project. The commands of the example are listed at the top of `main.c`. The default channel is 1, as on ESP32 boards.

## Test results

Works in both directions between a Pico 2 W and an ESP32-C6 with ESP-IDF, also while the Pico is connected to a network. Broadcast messages are not acknowledged or repeated, so 2 to 16 % of them were lost. Not run on a Pico W.
