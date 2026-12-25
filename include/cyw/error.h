// Errors, the same for the Pico and for programs in the chip
#pragma once
typedef enum {
    CYW_OK = 0,
    CYW_E_PIO = -1,           // no free PIO state machine or DMA channel
    CYW_E_NO_CHIP = -2,       // the bus test pattern did not come back
    CYW_E_CLOCK = -3,         // a chip clock did not start
    CYW_E_OTHER_CHIP = -4,    // not a CYW43439 as known here
    CYW_E_BAD_MHZ = -5,       // Wi-Fi CPU: 60 to 192, Bluetooth CPU: 24 to 120
    CYW_E_NO_START = -6,      // the program did not report in
    CYW_E_FAULT = -7,         // the program crashed; cyw_print_log() says where
    CYW_E_TIMEOUT = -8,       // no answer in time: it still works, or it hangs
    CYW_E_TOO_BIG = -9,       // does not fit into the memory
    CYW_E_BT_BUSY = -10,      // the Bluetooth CPU keeps its program until the next cyw_up()
    CYW_E_MODE = -11,         // a program with WIFI needs cyw_wifi, one without needs cyw_host
    CYW_E_NO_WIFI = -12,      // the Wi-Fi firmware does not run yet
    CYW_E_NOT_RUNNING = -13,  // cyw_run() was not called for this program, or it was stopped
    CYW_E_BUSY = -14,         // the program still works on the call before
    CYW_E_RANGE = -15,        // outside of the array
    CYW_E_ROM = -16,          // a chip with another ROM, the radio is not known there
    CYW_E_RADIO = -17,        // the radio did not start; cyw_print_log() says at which step
    CYW_E_TUNE = -18,         // the oscillator did not lock on this frequency
    CYW_E_NOT_STARTED = -19,  // _wait without the _start of the same function
    CYW_E_BUS = -20,          // no data came over the bus; cyw_up() cures it
    CYW_E_BAND = -21,         // no transmitting here: the carrier has to be from 2400 to 2483 MHz
} cyw_err_t;
