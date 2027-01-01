# Classic Bluetooth device without vendor firmware

A computer finds the Pico in its Bluetooth search by name and can connect to it. The Bluetooth firmware of the chip is not used. The whole device runs inside the chip:

- `classic.c` on the Bluetooth CPU: scan windows, the connection, acknowledgements
- `proto.c` on the Bluetooth CPU: the answers to link management (LMP) and to the control channel of L2CAP
- `board.c` on the Wi-Fi CPU: the shared data and the LED

The Pico only starts the programs, sets the address, the name and the class of device, and prints what happens. The data that all three share is in `shared.h`.

The hardware of the chip does a lot by itself. It answers an inquiry and a page, sets its clock by the other side, hops over the 79 channels 1600 times a second, and checks and makes the packet checksums. The program starts the scan windows, acknowledges and numbers the packets, and prepares the answers.

This is an experiment that shows how classic Bluetooth works. The device has no services. For products use BTstack, see `examples/bluetooth`.

## Usage

Flash the board and search for Bluetooth devices on a computer. "Pico classic" appears in the list. An iPhone does not show it, see [Test results](#test-results). The LED is on while somebody is connected. Over USB the Pico prints searches, connections and echoes.

What can be done with it:

- **Name:** the search shows it. The device sends up to 15 characters with its answer to the search (extended inquiry response) and the whole name when the other side connects and asks.
- **Echo:** an L2CAP echo request with up to 56 bytes of data is answered. On Linux `sudo l2ping <address>` should work, it sends 44 bytes; not tested.
- **Pairing or a service** such as a serial port: refused.

## Test results

| Other side | |
|---|---|
| Windows 10 | lists "Pico classic" in its search; a connection to a serial port is refused, as intended |
| Board with the vendor firmware | finds the device within 0.5 s, connects in 0.05 s and gets the name and the echoes. In 10 minutes with 5 echoes a second all came back right |
| iPhone (iOS 27.2.1) | does not list the device. With the class of headphones (`device_class = 0x240418` in `main.c`) it does and connects, but then reports that pairing failed, because the device has no services |

Works on the Pico W, the Pico 2 W and the PicoPad. When the other side disappears, the device notices it after 2 s and accepts a new connection. Not tested with Android or with `l2ping`.

## Limitations

- **No security:** no pairing, no authentication and no encryption.
- No services: no SDP, no serial port, no audio.
- One connection at a time, as the peripheral. No role switch, no power saving modes.
- Only the smallest packets: DM1 and DH1 are received, DM1 sent. L2CAP frames of up to 64 bytes, longer ones are ignored.
- No adaptive frequency hopping: the device says it does not support it, so the central uses all 79 channels.
