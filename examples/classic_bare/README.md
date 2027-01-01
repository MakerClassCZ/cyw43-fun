# Classic Bluetooth device without vendor firmware

A computer finds the Pico in its Bluetooth search by name and can connect to it. The Bluetooth firmware of the chip is not used. The whole device runs inside the chip:

- `classic.c` on the Bluetooth CPU: scan windows, the connection, acknowledgements
- `proto.c` on the Bluetooth CPU: the answers to link management (LMP) and to the control channel of L2CAP
- `board.c` on the Wi-Fi CPU: the shared data and the LED

The Pico only starts the programs, sets the address, the name and the class of device, and prints what happens. The data that all three share is in `shared.h`.

The hardware of the chip does a lot by itself. It answers an inquiry and a page, sets its clock by the other side, hops over the 79 channels 1600 times a second, and checks and makes the packet checksums. The program starts the scan windows, acknowledges and numbers the packets, and prepares the answers.

This is an experiment that shows how classic Bluetooth works. The device has no services. For products use BTstack, see `examples/bluetooth`.

## Usage

Flash the board and search for Bluetooth devices on a computer. "Pico classic" appears in the list. An iPhone does not show it, see below. The LED is on while somebody is connected. Over USB the Pico prints searches, connections and echoes.

What can be done with it:

- **Name:** the search shows it. The device sends up to 15 characters with its answer to the search (extended inquiry response) and the whole name when the other side connects and asks.
- **Echo:** an L2CAP echo request with up to 56 bytes of data is answered. On Linux `sudo l2ping <address>` should work, it sends 44 bytes; not tested.
- **Pairing or a service** such as a serial port: refused.

## Test results

The other side was a second board with the vendor firmware, driven with HCI commands, and a PC with Windows 10 (ASUS USB-BT500 adapter). The device was a Pico W, and a PicoPad with a Pico W, both in one room.

| | Result |
|---|---|
| Inquiry from the second board | found with its name in every one of 8 tries on three boards, in 0.02 to 0.5 s |
| Connection, name, 20 echoes, disconnection | 3 of 3, connected in 0.05 s |
| The same with the finished UF2, 10 echoes | 3 of 3 on each: PicoPad, Pico W, Pico 2 W |
| Echoes with 0 to 56 bytes of data, 10 of each size at once | 100 of 100 came back right |
| 10 minutes connected, 5 echoes of 44 bytes every second | all 2985 came back right; 81 of 39262 received packets had a wrong checksum and were repeated |
| 15 s connected without traffic | 601 packets received, none with a wrong checksum |
| Central switched off | noticed after 2.0 s, the next connection worked |
| Windows search of an address it had not seen before | listed as "Pico classic" in the first search, without a connection |
| Windows connects to a serial port | refused, as intended |

The 10 minutes were measured before the name was added to the answer to a search, everything else with the final code.

An iPhone 18 Pro (iOS 27.2.1) gets the answer to its search, but does not list the device. Of nine device classes only headphones (`device_class = 0x240418` in `main.c`) appeared in its Bluetooth settings. With this class the iPhone connected, exchanged the link messages and asked for the list of services (SDP). The device has none and refused, the iPhone reported that pairing failed and disconnected. It seems to remember the class for the address: afterwards it also listed the unchanged example, but not the same example with a new address.

Not tested with Android or with `l2ping`.

## Limitations

- **No security:** no pairing, no authentication and no encryption.
- No services: no SDP, no serial port, no audio.
- One connection at a time, as the peripheral. No role switch, no power saving modes.
- Only the smallest packets: DM1 and DH1 are received, DM1 sent. L2CAP frames of up to 64 bytes, longer ones are ignored.
- No adaptive frequency hopping: the device says it does not support it, so the central uses all 79 channels.
