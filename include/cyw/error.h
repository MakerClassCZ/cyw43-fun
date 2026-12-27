// Error codes shared by the host and chip programs
#pragma once
typedef enum {
    CYW_OK = 0,
    CYW_E_PIO = -1,           // no free PIO state machine or DMA channel
    CYW_E_NO_CHIP = -2,       // the bus test pattern could not be read
    CYW_E_CLOCK = -3,         // a chip clock did not start
    CYW_E_OTHER_CHIP = -4,    // not a supported CYW43439
    CYW_E_BAD_MHZ = -5,       // Wi-Fi CPU: 60 to 192, Bluetooth CPU: 24 to 120
    CYW_E_NO_START = -6,      // the program did not report its start
    CYW_E_FAULT = -7,         // the program crashed; cyw_print_log() prints where
    CYW_E_TIMEOUT = -8,       // no response in time: still working, or hung
    CYW_E_TOO_BIG = -9,       // does not fit into memory
    CYW_E_BT_BUSY = -10,      // the Bluetooth CPU keeps its program until the next cyw_up()
    CYW_E_MODE = -11,         // WIFI programs require cyw_wifi, all others cyw_host
    CYW_E_NO_WIFI = -12,      // the Wi-Fi firmware is not running yet
    CYW_E_NOT_RUNNING = -13,  // cyw_run() was not called for this program, or it was stopped
    CYW_E_BUSY = -14,         // the program is still processing the previous call
    CYW_E_RANGE = -15,        // index outside the array
    CYW_E_ROM = -16,          // unknown chip ROM version, radio not supported
    CYW_E_RADIO = -17,        // the radio did not start; cyw_print_log() prints the failed step
    CYW_E_TUNE = -18,         // the oscillator did not lock on this frequency
    CYW_E_NOT_STARTED = -19,  // _wait without a matching _start
    CYW_E_BUS = -20,          // no data on the bus; recover with cyw_up()
    CYW_E_BAND = -21,         // transmission refused: the carrier must be from 2400 to 2483 MHz
    CYW_E_RESET = -22,        // the chip was reset by cyw_watchdog(); cyw_run() restarts it
} cyw_err_t;
