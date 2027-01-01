# micro:bit radio over USB

Exchanges radio messages with BBC micro:bits, V1 and V2: the numbers, strings and values of MakeCode, and the strings of MicroPython. No extra hardware, the Wi-Fi radio of the Pico W does it.

The board receives all groups on one channel. It transmits only after a command, see the top of `main.c`:

```
g 1                group to send to
n 12.5             like "radio send number"
t hello            like "radio send string", up to 19 characters
v temp 21          like "radio send value"
m hello            like radio.send("hello") in MicroPython, up to 29 characters
```

Received messages look like this:

```
7.337 s   -67 dBm  group  42  value temp = 21
```

## Settings of the micro:bit

MakeCode: `radio set group`. MicroPython: `radio.config(group=1)` and `radio.on()`. The default channel of both is 7 (2407 MHz), also here. MicroPython can use other data rates and addresses, they are not supported.

There are no acknowledgements in this protocol, so a lost message stays lost. Channel 7 overlaps with Wi-Fi channel 1. If messages get lost, choose another one: `radio set frequency band`, `radio.config(channel=44)`, and here `c 44`.

## Test results

Not tested with a real micro:bit. Tested on a Pico W with a Feather nRF52840, which has the chip family of the micro:bit V2, using the radio settings and message formats of the official source code. On a quiet channel 99 to 100 % of the messages arrived, on a channel with Wi-Fi traffic about 95 %.

The program also builds for the Pico 2 W but was not run on it. Range was not measured.

## Use in your own project

`radio.c`, `types.h` and [modules/gfsk1m](../../modules/gfsk1m) are a complete program for the chip, see `CMakeLists.txt`. `microbit_send()` transmits a frame, `microbit_pop_frames()` returns the received ones.
