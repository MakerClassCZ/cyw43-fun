# Matter light over Thread

Controls the LED of the board as a Matter light, using [matter-c](https://github.com/esp-dev/matter-c) on top of the Thread example. The radio module [ieee802154](../../modules/ieee802154) overclocks the Wi-Fi CPU to 160 MHz.

## Usage

This is a separate CMake project; the build commands are at the top of its `CMakeLists.txt`.

1. Enter the Thread network over USB, as in `examples/thread`. Commissioning over Bluetooth is not supported.
2. Add the device to Home Assistant or another controller with the code 2333-171-2339 within 15 minutes after start. Restart the board to open another 15-minute window.

Paired controllers are stored in flash.

## Limitations

- Every board uses the same code, PIN (20202021) and key: the public development identity of the Matter SDK (test vendor FFF1). The controller must accept test devices; Home Assistant does.
- matter-c is at an early stage and not certified. It presents a colour light, so the controller shows brightness and colour, but the LED only turns on and off.
- matter-c does not support Thread. `matter-c.patch` adds the Network Commissioning and Thread Network Diagnostics clusters and fixes one bug. Apply it to commit 02d521e: `git -C matter-c apply matter-c.patch`. The patch and `identity.h` are Apache-2.0, see `examples/matter/LICENSE-Apache-2.0.txt`.
- It uses about 600 KB of flash and 71 KB of heap, or 105 KB of heap during commissioning.

## Test results

Pico W and Pico 2 W with Home Assistant 2026.8.1 (Matter server with SDK 2025.7.0) and a controller based on matter.js 0.18.2:

- Commissioning takes 9 to 19 s, a command 40 to 110 ms. The board reconnects after a restart; the first command then took 13 s.
- Commissioning from an iPhone through the Home Assistant app failed for an unknown reason. Apple Home and Google Home were not tested.

These tests were done before the radio module used the PSM. Since then only the Thread connection has been tested (joining and pings), not a Matter controller.
