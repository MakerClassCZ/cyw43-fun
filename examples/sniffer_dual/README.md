# Dual-channel Thread and Zigbee sniffer

Captures two channels 10 MHz apart at the same time, such as 15 and 17 or 20 and 22. `python examples/sniffer_dual/wireshark.py PORT 20` shows channels 20 and 22 in one Wireshark window, in chronological order with a common clock. Filter one channel with `wpan-tap.ch_num == 22`.

## How it works

The radio is tuned halfway between the channels. The PSM separates them (`split.py`) and the Wi-Fi CPU decodes both in turn (`radio.c`). The Wi-Fi CPU runs at 160 MHz (overclocked).

## Limitations

- It is more sensitive to interference than `examples/sniffer`: a Pico W (PicoPad) lost 7 % of the frames on one channel where the single-channel sniffer lost 1 %. Use that one if you need only one channel.
- A frame 39 dB weaker than a simultaneous frame on the other channel is lost. A difference of 24 dB caused no loss.

## Test results

With an ESP32-C5 and an ESP32-C6 transmitting continuously, one on each channel, a Pico 2 W lost 5 of 1739 frames, although most of them overlapped with a frame on the other channel.
