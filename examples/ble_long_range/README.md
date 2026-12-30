# Bluetooth LE Long Range over USB

Receives and sends Bluetooth LE Long Range advertisements (LE Coded PHY, 125 and 500 kb/s) with the Wi-Fi radio of the Pico W. Its Bluetooth radio does not offer this mode. The program in the Wi-Fi CPU does the modulation, the error correction and the change to the data channel.

It prints the name and the data of every advertisement, and decodes the Remote ID of drones: serial number, position, altitude, speed and operator. Many drones send Remote ID over Wi-Fi or normal Bluetooth LE instead, this program does not receive those.

```
12.875 s   -65 dBm  S=8  channel 38  c6:05:04:03:02:01  Remote ID
    drone TEST-DRONE-0001
    position 50.000000 14.400000, altitude 325.0 m, speed 10.00 m/s, direction 215
```

The board transmits only after the command `n`, see the top of `main.c`:

```
n Pico             advertises this name twice a second, until x
r 2                500 kb/s instead of 125 kb/s
c 37               listen on channel 37 instead of 38
```

To see the name on a phone, use an app that can scan on the LE Coded PHY, and a phone that supports it.

## Test results

The Pico W was in a PicoPad at -4 dBm, all boards in one room.

An ESP32-C6 with NimBLE, scanning on the LE Coded PHY only, received 32 of about 36 advertisements of the Pico, both at 125 kb/s and at 500 kb/s.

For numbers in both directions the other side was a Feather nRF52840. Its radio does the coding in hardware. Received of 100, with 30 bytes of data:

| | 125 kb/s | 500 kb/s |
|---|---|---|
| Feather to Pico, advertisement and its data packet | 93 | 98 |
| Pico to Feather, data packet | 99 | 100 |
| Feather to Pico, single packets at -80 dBm | 96 | 97 |
| Feather to Pico, single packets at -99 dBm | 86 | 25 |

Most of the losses at strong signals come from short bursts of other devices: a packet at 125 kb/s is long, and the error correction does not repair a gap of 0.1 ms.

Remote ID was tested with messages in the format of [opendroneid-core-c](https://github.com/opendroneid/opendroneid-core-c), sent by the Feather.

## Limitations

- Advertisements only, no connections and no scan requests.
- It listens on one of the three primary channels. Senders use all three.
- Data that continues in a second packet is printed as separate advertisements.
- While it follows one advertisement to its data channel, it misses others.
- It follows an advertisement for at most 200 ms; data announced for later is not received.
- The program builds for the Pico 2 W but was not run on it. Range was not measured, and no real drone was received.

## Use in your own project

`radio.c`, `types.h` and [modules/gfsk1m](../../modules/gfsk1m) are a complete program for the chip, see `CMakeLists.txt`. `ble_long_range_pop_packets()` returns the packets, `ble_long_range_advertise()` sends an advertisement with up to 245 bytes of data.
