# A receiver for SDR programs

A receiver for SDR programs, 250 000 samples a second without a gap.

Start `python examples/sdr/rtl_tcp.py PORT`, and choose the source RTL-TCP at 127.0.0.1 in SDR++, GNU Radio or others.

Two boards on one USB hub lose samples, as one takes half of what USB can carry.
