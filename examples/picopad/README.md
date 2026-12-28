# Radio toolkit for the PicoPad

![Menu, spectrum, Thread and SDR screens](../../docs/img/picopad.png)

Six radio tools with a menu, for a [PicoPad](https://picopad.eu) with a Pico W or Pico 2 W. The Wi-Fi chip runs our own programs; no vendor firmware is loaded.

| screen | shows | left/right | up/down | X |
|---|---|---|---|---|
| Spectrum | power on each frequency, with a waterfall | range | gain | clear |
| Wi-Fi networks | name, channel, security and signal strength | | | clear |
| Bluetooth LE | advertising devices nearby | | | clear |
| Thread, Zigbee | IEEE 802.15.4 networks on channels 11 to 26 | channel, or all | | clear |
| SDR++ | 250 kHz around the tuned frequency, also sent to the PC | tune | gain | tuning step |
| Web browser | state of the connection to the web page | | | |

A opens a screen, then holds the picture. B returns to the menu, Y goes to the next screen.

The app only receives.

- **Spectrum** has three ranges: 2402 to 2481 MHz (35 sweeps per second), 2360 to 2519 MHz (18) and 2300 to 2856 MHz in 4 MHz steps (20). Bars are the average, yellow lines the recent peak. The antenna is made for 2.4 GHz, so the sensitivity outside of it is lower.
- **Wi-Fi networks** are received by the Wi-Fi hardware of the chip.
- **Bluetooth LE** advertisements are decoded in software from the samples of the Wi-Fi radio.
- **Thread, Zigbee** listens on each channel for 250 ms. A quiet network can take a minute or more to appear; stay on its channel to find it sooner. Contents of the messages are encrypted and not shown.
- **SDR++**: run `python examples/sdr/rtl_tcp.py PORT` and select an RTL-TCP source at 127.0.0.1, see [`sdr`](../sdr). The screen opens by itself when the PC connects.
- **Web browser**: open [espargos.net/espsdr/app](https://espargos.net/espsdr/app/) in Chrome or Edge, click Connect and choose the board. The page shows 20 MHz of spectrum. It was written for ESP32 chips by [ESP-SDR](https://github.com/ESPARGOS/esp-sdr), so the board reports itself as an ESP32-C61. The screen opens by itself.

Tested on a PicoPad with a Pico W. It also runs on a Pico 2 W, but that board was tested without a PicoPad: the display, the buttons and receiving Thread messages were not checked there.

## Files

`main.c` has the menu, buttons and USB; each screen is one file with the functions listed in `screen.h`, and its chip program is in `chip/`. To add a screen, write such a file and add it to `screens[]` in `main.c`. The Thread and SDR screens use [modules/ieee802154](../../modules/ieee802154) and [`sdr`](../sdr).

For testing over USB, send a line: `open 1` to `open 6`, `key` with one of `u d l r a b x y`, `state`, or `shot` for the picture as text.

The font is Terminus 6x12 under the SIL Open Font License, see [LICENSE-Terminus.txt](LICENSE-Terminus.txt).
