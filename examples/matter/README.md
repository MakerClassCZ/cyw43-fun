# A Matter light on Thread

A Matter light on Thread, the LED of the board, with [matter-c](https://github.com/esp-dev/matter-c) on top of the Thread example. Home Assistant or another controller adds it with the code 2333-171-2339 and switches it. Type the Thread network on USB first, as in `examples/thread`; adding over Bluetooth is not there.

The radio is the module [ieee802154](../../modules/ieee802154), which runs the Wi-Fi CPU at 160 MHz. That is overclocking.

The board can be added in the first 15 minutes after its start (restart it for another 15), and remembers its controllers in the flash.

## Tested

On a Pico W and a Pico 2 W with Home Assistant 2026.8.1 (Matter server with SDK 2025.7.0) and with a controller made of matter.js 0.18.2: adding takes 9 to 19 s, a command 40 to 110 ms, and the board is back by itself after a restart; the first command after a restart took 13 s. Adding with an iPhone through the app of Home Assistant did not work, and the reason is not known. Apple Home and Google Home were not tried. It takes about 600 KB of flash, 71 KB of heap when idle and 105 KB while it is added.

Since the PSM does a part of the work of the radio, it was only tested as a Thread device: it joined and answered pings, but no controller has added it.

## Good to know

- Every board has the same code, the same PIN (20202021) and the same key: the public development identity of the Matter SDK (test vendor FFF1). A controller must be set to accept test devices; Home Assistant is.
- matter-c is young and not certified, and its light is a colour light: the controller shows brightness and colour, the LED only knows on and off.
- matter-c has no Thread yet. `matter-c.patch` adds it (the clusters Network Commissioning and Thread Network Diagnostics) and repairs one error: `git -C matter-c apply matter-c.patch` on its commit 02d521e. The patch and `identity.h` are under Apache-2.0 like their sources, see `examples/matter/LICENSE-Apache-2.0.txt`.
- It is a project of its own, the build is at the top of its `CMakeLists.txt`.
