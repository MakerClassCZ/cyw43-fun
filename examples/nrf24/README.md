# nRF24L01+ messages over USB

Exchanges messages with devices that use the nRF24L01+ protocol (Enhanced ShockBurst), without an nRF24 module. The Wi-Fi radio of the Pico W receives and transmits, and the Wi-Fi CPU at 160 MHz does the rest: 1 Mb/s, 2 Mb/s and 250 kb/s, acknowledgements, retries, dynamic and fixed payload length, payloads in acknowledgements, and six pipes.

The commands are listed at the top of `main.c`. The board transmits only after the command `a` or `t`:

```
a 1Node            listen at this address and acknowledge
t 2Node hello      send, up to 15 times until acknowledged
```

## Settings for the RF24 library

The other side needs the same channel, data rate, address length and payload type:

```cpp
radio.setChannel(44);               // the default of RF24 is 76
radio.setDataRate(RF24_1MBPS);
radio.enableDynamicPayloads();      // or setPayloadSize(32) and the command: l 32
radio.setRetries(5, 15);            // delay 1500 us
radio.openReadingPipe(1, (const uint8_t *)"2Node");
radio.openWritingPipe((const uint8_t *)"1Node");
```

The CRC has 16 bits, the default of RF24.

## Test results

Not tested with a real nRF24L01+. The other side was a Feather nRF52840 with the library [nrf_to_nrf](https://github.com/TMRh20/nrf_to_nrf), which implements the same protocol. The Pico W was in a PicoPad at -4 dBm, both boards in one room, on channel 44. Received messages of 100, with a payload of 32 bytes:

| | 1 Mb/s | 2 Mb/s | 250 kb/s |
|---|---|---|---|
| Feather to Pico, one try | 97 | 99 | 94 |
| Pico to Feather, one try | 99 | 98 | 100 |
| Both directions, acknowledged, with retries | 100 | 100 | 100 |

These numbers are from moments without other signals nearby. Interference costs retries, most of them at 2 Mb/s: there the CPU searches for the address slower than the signal comes.

The program also builds for the Pico 2 W but was not run on it. Range was not measured.

## Use in your own project

`radio.c` and `types.h` are a complete program for the chip, see `CMakeLists.txt`. `main.c` uses pipe 0 only. For more pipes write `address` (5 bytes for pipe 0, one unused, 5 bytes for pipe 1), `others` (the first bytes of the addresses of pipes 2 to 5) and `pipes` (a bit mask). `ack_payload` (length, data) goes with every acknowledgement until you change it.
