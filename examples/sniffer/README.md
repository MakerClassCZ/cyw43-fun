# A sniffer of Thread and Zigbee for Wireshark

A sniffer of Thread and Zigbee for [Wireshark](https://www.wireshark.org). `python examples/sniffer/wireshark.py PORT CHANNEL` starts Wireshark and shows the frames as they come; with `-w file.pcap` it writes a file. It needs `pyserial`.

The radio is the module [ieee802154](../../modules/ieee802154), which runs the Wi-Fi CPU at 160 MHz. That is overclocking.

Every frame has its channel, its strength in dBm and its time in microseconds, and acknowledgements are there too.

The board never sends. Thread and Zigbee encrypt, so Wireshark shows only the headers until you give it the key of your network.

## What it misses

Frames with a wrong checksum are left out and only counted, and so are those the chip gave up because it was too slow. Both counts are mostly noise that looked like the start of a frame: next to an ESP32-C6 that listened on the same channel, the Pico 2 W missed 50 of the 1826 frames the C6 heard (2.7 %), at most 15 of the 231 given up can have been among them, and it heard 119 that the C6 missed.

## Tested

On a Pico 2 W with Wireshark 4.6.0: 1130 frames of a Thread network in 45 s, all read by Wireshark, none lost on the way to the PC, and an acknowledgement begins 194 us after the end of its frame (the standard says 192).
