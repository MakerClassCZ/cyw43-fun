# ESP-NOW with the standard Wi-Fi firmware

ESP-NOW on a Pico W, compatible with ESP32 boards. The Wi-Fi firmware in pico-sdk can already send, receive and acknowledge these frames, so this example needs neither cyw43-fun nor any change to the chip.

It also works while the Pico is connected to a Wi-Fi network; the ESP32 must then use the channel of that network. Messages are up to 250 bytes and unencrypted.

## Usage

Copy `espnow.c`, `espnow.h` and the `--wrap` line from `CMakeLists.txt` into your project. The commands of the example are listed at the top of `main.c`. The default channel is 1, as on ESP32 boards.

## Test results

Pico 2 W against ESP-NOW from ESP-IDF on an ESP32-C6, channel 6: 120 of 120 messages were delivered and acknowledged in each direction while connected to a network with a ping running. At -90 dBm some acknowledgements were lost. Broadcast messages are not retransmitted, and 2 to 16 of 100 were lost. On a Pico W the example was only compiled.
