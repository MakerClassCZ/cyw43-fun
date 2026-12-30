# SDR receiver

Streams 250 000 samples per second without gaps to SDR programs.

Run `python examples/sdr/rtl_tcp.py PORT` and select an RTL-TCP source at 127.0.0.1 in SDR++, GNU Radio or another program.

The range is 2301 to 2860 MHz. Reception of signals was tested from 2390 to 2500 MHz and with LTE at 2670 MHz: the antenna and the input stage are made for 2.4 GHz, so expect less sensitivity outside of that. The tuning limits differ per board; one Pico W reached 2257 to 2861 MHz.

The crystal of each board is slightly off, so signals can appear up to tens of kHz away from their real frequency. Correct it with *PPM Correction* in SDR++: at 2450 MHz, 1 ppm is 2.45 kHz, and a negative value moves the signals down.

The command `W` instead of `F` streams 1 000 000 samples per second with 2 bits each for I and Q, for signals below the noise. The format is described in [stream.h](stream.h), [examples/lte](../lte) uses it.

One board uses about half of the USB bandwidth, so two boards on the same hub lose samples.
