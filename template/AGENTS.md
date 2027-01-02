# Project instructions

This project uses cyw43-fun to run code inside the Wi-Fi chip of the Pico W: `chip.c` runs on the chip, `main.c` on the Pico.

Before you write or change code that uses the chip, read `AGENTS.md` in the cyw43-fun folder. Its path is `CYW43_FUN_PATH` in `CMakeLists.txt`, at the time of creation `@CYW43_FUN_PATH@`. Use the API and the examples of that checkout.

To build on another machine, pass `-DCYW43_FUN_PATH=/path/to/cyw43-fun` to CMake.
