# SDR receiver

Streams 250 000 samples per second without gaps to SDR programs.

Run `python examples/sdr/rtl_tcp.py PORT` and select an RTL-TCP source at 127.0.0.1 in SDR++, GNU Radio or another program.

One board uses about half of the USB bandwidth, so two boards on the same hub lose samples.
