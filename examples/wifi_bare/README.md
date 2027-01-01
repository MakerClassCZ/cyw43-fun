# Wi-Fi client without vendor firmware

A WPA2 client that uses neither the vendor firmware nor its microcode. It scans for the network, connects, gets an IP address over DHCP and downloads a page over HTTP.

`wmac.c` runs on the chip and handles frames, acknowledgements, retries and encryption. On the Pico, `wifi.c` manages the connection and the lwIP interface, and `wpa.c` derives the keys with Mbed TLS from pico-sdk. No overclocking is needed.

This is an experiment that shows how Wi-Fi works. For products use the pico-sdk driver.

## Usage

Enter the network name and password over USB; the commands are listed at the top of `main.c`. They are kept only in RAM.

The example requires the pico-sdk submodule `lib/mbedtls` or `PICO_MBEDTLS_PATH`. Without it the example is skipped.

## Limitations

- No open networks, WPA3, required protected management frames (PMF), 802.11n, power saving or access point mode.
- As with any WPA2 client without PMF, a nearby attacker can disconnect it with forged frames, but cannot read or change the data.
- Behaviour over weeks or with other routers has not been tested.

## Test results

Tested on a Pico W and a Pico 2 W:

- **Speed:** 1 MB from the internet through a home router takes about 1.7 s.
- **Stability:** stayed connected to a home router for almost 4 hours. This was before random backoff was added; the current version has not had such a long test.
- **Access points:** a home router, ESP32-S3, ESP32-C6, and a Pico with the pico-sdk firmware. Changes of the group key work. A wrong password is rejected.
- **Security:** key derivation and the rejection of forged and replayed messages were verified on a PC.
