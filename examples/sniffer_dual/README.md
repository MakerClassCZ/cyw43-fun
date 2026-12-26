# A sniffer for two channels at once

A sniffer for two channels at the same time, 10 MHz apart, such as 15 and 17 or 20 and 22. `python examples/sniffer_dual/wireshark.py PORT 20` shows channels 20 and 22 together in Wireshark, in the right order and with one clock; the filter `wpan-tap.ch_num == 22` shows one of them.

## How it works

The radio is tuned to the middle, the PSM takes the samples apart into both channels (`split.py`), and the CPU of the chip reads them by turns (`radio.c`).

## What it misses

With an ESP32-C5 and an ESP32-C6 sending on both channels without a pause, a Pico 2 W lost 5 of 1739 frames, though most of them overlapped one on the other channel. Other signals nearby disturb it more than `examples/sniffer`: a PicoPad (Pico W) lost 7 % of the frames on one channel where the other sniffer lost 1 %. For one channel use that one. A frame 39 dB weaker than one on the other channel at the same time is lost, 24 dB did no harm.
