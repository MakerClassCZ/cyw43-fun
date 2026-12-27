# Thread and Zigbee sniffer for Wireshark

`python examples/sniffer/wireshark.py PORT CHANNEL` starts [Wireshark](https://www.wireshark.org) with a live capture; `-w file.pcap` writes to a file instead. It requires `pyserial`.

Each frame includes its channel, signal strength in dBm and a timestamp in microseconds. Acknowledgements are captured too. The board never transmits. Thread and Zigbee traffic is encrypted, so Wireshark shows only the headers unless you enter the network key.

The radio module [ieee802154](../../modules/ieee802154) overclocks the Wi-Fi CPU to 160 MHz.

## Limitations

Frames with a wrong checksum, and frames dropped because the chip was too slow, are counted but not captured. Most of them are noise mistaken for the start of a frame. Compared with an ESP32-C6 on the same channel, a Pico 2 W missed 50 of the 1826 frames received by the C6 (2.7 %) and received 119 that the C6 missed. Of the 231 dropped frames, at most 15 could have been among those 50.

## Test results

Pico 2 W with Wireshark 4.6.0: 1130 frames of a Thread network in 45 s, all decoded by Wireshark and none lost between the board and the PC. Acknowledgements were captured 194 us after the end of the frame; the standard specifies 192 us.
