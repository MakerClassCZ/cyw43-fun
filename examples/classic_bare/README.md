# Classic Bluetooth device without vendor firmware

A computer or a phone finds the Pico in its Bluetooth search by name and can connect to it. The Bluetooth firmware of the chip is not used. The whole device runs inside the chip:

- `classic.c` on the Bluetooth CPU: scan windows, the connection, acknowledgements
- `proto.c` on the Bluetooth CPU: the answers to link management (LMP) and to the control channel of L2CAP
- `board.c` on the Wi-Fi CPU: the shared data and the LED

The Pico only starts the programs, sets the address, the name and the class of device, and prints what happens. The data that all three share is in `shared.h`.

The hardware of the chip does a lot by itself. It answers an inquiry and a page, sets its clock by the other side, hops over the 79 channels 1600 times a second, and checks and makes the packet checksums. The program starts the scan windows, acknowledges and numbers the packets, and prepares the answers.

This is an experiment that shows how classic Bluetooth works. The device has no services. For products use BTstack, see `examples/bluetooth`.

## Usage

Flash the board and search for Bluetooth devices on a computer or a phone. "Pico classic" appears in the list. The LED is on while somebody is connected. Over USB the Pico prints searches, connections and echoes.

What can be done with it:

- **Name:** the search shows it. The other side connects for a moment to ask.
- **Echo:** an L2CAP echo request with up to 9 bytes of data is answered. On Linux `sudo l2ping -s 9 <address>` should send one; not tested.
- **Pairing or a service** such as a serial port: refused.

## Test results

The other side was a second board with the vendor firmware, driven with HCI commands, and a PC with Windows 10 (ASUS USB-BT500 adapter). The device was a Pico W, and a PicoPad with a Pico W, both in one room.

| | Result |
|---|---|
| Inquiry from the second board | found in every one of 8 tries, in 0.02 to 0.6 s |
| Connection, name, 20 echoes, disconnection | 6 of 6, connected in 0.05 s, all 120 echoes answered |
| The same with the finished UF2, 10 echoes | 3 of 3 on the PicoPad, 3 of 3 on the Pico W |
| 15 s connected without traffic | 601 packets received, none with a wrong checksum |
| Central switched off | noticed after 2.0 s, the next connection worked |
| Windows search, both boards at once | both listed; the first search showed them without a name, the second as "Pico classic" |
| Windows connects to a serial port | refused, as intended |

The first four rows were measured with the programs loaded through the monitor, before the last change of the inquiry scan setting; the UF2 rows and the Windows rows with the final code. Not tested with a phone, with `l2ping`, or on a Pico 2 W.

## Limitations

- **No security:** no pairing, no authentication and no encryption.
- No services: no SDP, no serial port, no audio.
- One connection at a time, as the peripheral. No role switch, no power saving modes.
- Only the smallest packets (DM1, DH1 received). L2CAP frames of up to 17 bytes, in one packet.
- No adaptive frequency hopping: the device says it does not support it, so the central uses all 79 channels.
- The name is not in the answer to a search (no extended inquiry response).
