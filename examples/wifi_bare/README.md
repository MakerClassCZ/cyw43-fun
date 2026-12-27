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

- **Random backoff** was added after the measurements below. Two Pico W boards sending to each other at 24 Mb/s: 16 to 18% of transmissions fail, before it was 51%, and together they deliver about 11% more. Downloads of 1 MB from a Pico W access point took 2.13 s (median of 19), against 2.06 s without backoff in the same hour. At a home router, 1 MB from the internet took 1.71 s (median of 48, all correct), against 1.61 s without backoff.
- **Between a Pico W and a Pico 2 W**, channel 6, one of them as an access point with the pico-sdk firmware: 1 MB in 1.3 to 1.5 s, about 5.5 to 6 Mb/s. A wrong password is rejected. In six minutes at full load the Pico 2 W received 30 of 30 pages correctly and 12000 of 12000 pings; 27 of 37140 frames sent to it were retransmitted.
- **Home router**, channel 1, -62 dBm: a Pico 2 W stayed connected for the whole test of 3 hours and 50 minutes. All 46 downloads of 1 MB from the internet were correct, most took 1.4 s, and 55186 of 55200 pings were answered.
- **ESP32-S3 and ESP32-C6 access points:** the client connected to both. The C6 changed the group key every minute, and both boards followed all four changes.
- **Security:** key derivation and the rejection of forged and replayed messages were verified on a PC.
