# Thread and Zigbee sniffer for Wireshark

`python examples/sniffer/wireshark.py PORT CHANNEL` starts [Wireshark](https://www.wireshark.org) with a live capture; `-w file.pcap` writes to a file instead. It requires `pyserial`.

Each frame includes its channel, signal strength in dBm and a timestamp in microseconds. Acknowledgements are captured too. The board never transmits. Thread and Zigbee traffic is encrypted, so Wireshark shows only the headers unless you enter the network key.

The radio module [ieee802154](../../modules/ieee802154) overclocks the Wi-Fi CPU to 160 MHz.

## Limitations

Frames with a wrong checksum, and frames dropped because the chip was too slow, are counted but not captured. Most of them are noise mistaken for the start of a frame. A few percent of the frames can be missed, about as many as with an ESP32-C6.

## Test results

Tested on a Pico 2 W with Wireshark 4.6.0 and a Thread network: Wireshark decodes all frames, and none are lost between the board and the PC.
