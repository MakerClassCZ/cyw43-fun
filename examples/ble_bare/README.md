# Bluetooth LE device without vendor firmware

A phone or a computer connects to the Pico, switches the LED and reads the temperature of the chip. The Bluetooth firmware of the chip is not used. The whole device runs inside the chip:

- `ble.c` on the Bluetooth CPU: advertising, the connection and its control messages
- `gatt.c` on the Bluetooth CPU: the services and their values. Edit its table to make your own
- `board.c` on the Wi-Fi CPU: the LED and the temperature sensor

The Pico only starts the programs, sets the name and prints what happens. The data that all three share is in `shared.h`.

This is an experiment that shows how Bluetooth LE works. For products use BTstack, see `examples/bluetooth`.

## Usage

Flash the board and open an app for Bluetooth LE devices, for example nRF Connect or LightBlue. Connect to "Pico BLE".

- **LED:** service `e5b10001-5be0-4c31-8f4b-2d7e519a4343`, characteristic `e5b10002-...`. Write the byte 1 or 0.
- **Temperature:** the standard service Environmental Sensing. Some apps show the two bytes as they are: `C4 09` = 0x09C4 = 25.00 degrees.

Over USB the Pico prints connections and changes of the LED. Send `l` to switch the LED from there.

Phones and computers remember the services of a device. After changing the table in `gatt.c`, change the address in `main.c` too, or clear the memory of the phone.

## Test results

With a Pico W and a PicoPad with a Pico W, and a PC with Windows 10 (ASUS USB-BT500 adapter): finding the device, connecting three times in a row, switching the LED and reading the values. On a Pico 2 W the finished UF2 was tried the same way: three connections, LED and temperature right.

With a PicoPad and an iPhone 18 Pro (iOS 27.2.1): connecting, switching the LED and reading the temperature, and a new connection after Bluetooth was switched off in the phone. 2.6 % of connection events were missed. Android was not tried.

Lost signal, tried once on the Pico W: the device ended the connection when its time limit passed, advertised again and accepted a new connection.

Counters over USB show 5 to 7 % of connection events missed. The next event repeats the data, so nothing is lost. A second board listened to 181 events of one connection channel: the device missed 9 of them, and in 8 of these the second board heard nothing from the PC either.

## Limitations

- **No security:** no pairing and no encryption. Anybody nearby can connect and switch the LED.
- One connection at a time, 1 Mb/s, up to 20 bytes in one value. No notifications.
- The name is part of the advertisement. Requests for more data (scan requests) are not answered.
