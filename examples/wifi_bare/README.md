# A Wi-Fi client without the firmware of the chip

A Wi-Fi client without the firmware of the Wi-Fi chip and without microcode of its maker. It finds your WPA2 network, joins, gets an address and downloads a page over HTTP.

`wmac.c` runs in the chip: frames, acknowledgements, repeating, encryption. `wifi.c` joins and connects it to lwIP, and `wpa.c` makes the keys with the Mbed TLS of pico-sdk; both run in the Pico. No overclocking is needed.

## Using it

Type the name of the network and the password on USB, the commands are at the top of `main.c`; they stay in the RAM only.

It needs the submodule `lib/mbedtls` of pico-sdk, or `PICO_MBEDTLS_PATH`; without it the example is left out.

## What it cannot do

Open networks, WPA3, networks that insist on protected management frames, 802.11n, saving power, being an access point.

It is an experiment that shows how Wi-Fi works, for a product take the driver of pico-sdk.

## Tested

On channel 6 on a Pico W and a Pico 2 W, with the other one as the access point (firmware of pico-sdk): 1 MB in 1.3 to 1.5 s, which is about 5.5 to 6 Mb/s, and a wrong password is refused. In six minutes at full load the Pico 2 W got 30 of 30 pages with the right content and 12000 of 12000 pings, and 27 of the 37140 frames for it had to be repeated.

At a home router (channel 1, -62 dBm) a Pico 2 W ran for 3 hours and 50 minutes without losing the network: 46 of 46 downloads of 1 MB from the internet were right, most took 1.4 s, and 55186 of 55200 pings came back.

It also joined access points of an ESP32-S3 and an ESP32-C6. The second one changed the key for the frames to everybody every minute, and both boards followed all four times.

## Security

A PC checked the keys and the refusal of forged and repeated messages. As with every WPA2 client without protected management frames, somebody nearby can throw it out of the network with forged frames, but not read or change the data. How it works for weeks or with other routers is not known.
