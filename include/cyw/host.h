// Host-side API for the RP2040 and RP2350: loads and controls programs on the CYW43439 and accesses
// its memory. Functions returning int return CYW_OK (0) or a cyw_err_t.
//
//     cyw_check(cyw_run(&chip));     // chip = the name passed to cyw_add_program()
//     cyw_check(chip_blink(100));    // a function of the program, see CYW_CALL() in cyw_chip.h
//     cyw_print_log();
//
// There are two CMake libraries:
//   cyw_host  replaces the Wi-Fi firmware. It cannot be combined with pico_cyw43_arch, because both
//             drive the same pins.
//   cyw_wifi  runs programs alongside the Wi-Fi firmware. pico_cyw43_arch controls the chip; call
//             cyw43_arch_init() and cyw43_arch_enable_sta_mode() first. cyw_up(), cyw_down() and the
//             Bluetooth CPU functions are not available.
//
// Not thread-safe: call it from one core and not from interrupts.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cyw/error.h"  // CYW_OK, CYW_E_TIMEOUT and so on
#ifdef __cplusplus
extern "C" {
#endif

const char *cyw_strerror(int err);  // also for errors returned by program functions

// Returns if err is CYW_OK. Otherwise it never returns and prints the error and the program output
// every second.
void cyw_check(int err);

// ---- Programs -----------------------------------------------------------------------------------

// Loads and starts a program built with cyw_add_program(), then waits until its cyw_setup()
// returns. All variables are initialized. Powers the chip up if needed. Also restarts a program
// after a crash or a hang; if that fails, use cyw_up().
//
// Programs built with BT run on the Bluetooth CPU and can be loaded once after each cyw_up(). One
// program per CPU can run at the same time.
//
// With cyw_wifi, the memory is allocated from the Wi-Fi firmware. Load large programs before or
// right after joining a network. Wi-Fi keeps running after a crash. Recovering from a hang requires
// cyw43_arch_deinit() and cyw43_arch_init().
typedef struct cyw_program cyw_program_t;
int cyw_run(const cyw_program_t *program);

// Stops a program. With cyw_wifi it waits until cyw_loop() returns and frees the memory; with
// cyw_host the memory contents are preserved. A program on the Bluetooth CPU can only be stopped
// with cyw_up() or cyw_down().
int cyw_stop(const cyw_program_t *program);

// Prints new printf() output of the programs, prefixed with the program name, and the source line
// of any crash. Call it regularly, for example in the main loop.
void cyw_print_log(void);

// Timeout for calls to program functions, 1000 ms by default; 0 = no limit
void cyw_set_timeout(const cyw_program_t *program, uint32_t ms);

// For asynchronous calls:
//     chip_work_start(5);
//     while (!cyw_ready(&chip)) draw();       // or cyw_wait(&chip, 20000)
//     int e = chip_work_wait(&result);
// cyw_ready() also returns true if the program crashed or is not running. cyw_wait() takes a
// separate timeout; after CYW_E_TIMEOUT you can wait again.
bool cyw_ready(const cyw_program_t *program);
int cyw_wait(const cyw_program_t *program, uint32_t ms);

// Reading a queue while doing something else. _pop_ of a queue is _pop_start_ and _pop_finish_:
//     int n = chip_pop_start_blocks(blocks, 2);  // returns at once; negative on error
//     while (n > 0 && !cyw_pop_ready()) work();  // the items are on their way into blocks[]
//     if (n > 0) n = chip_pop_finish_blocks();   // waits if needed; now n items are valid
// One queue at a time. Other pops return CYW_E_BUSY until finish. Stopping or replacing the
// program cancels the read and finish returns 0. Other bus accesses wait for the read to end.
// With cyw_host, do not measure the supply voltage on pin 29 before cyw_pop_ready().
bool cyw_pop_ready(void);

// ---- Power, only with cyw_host ------------------------------------------------------------------

// cyw_up() power-cycles the chip in 0.08 s, which also recovers it from a hang. It is not needed
// before the first cyw_run(), which powers the chip up. cyw_down() powers the chip off.
//
// The bus clock is the system clock of the Pico divided by a whole number, 50 MHz at most. It is set
// here, so call set_sys_clock_khz() before.
int cyw_up(void);
void cyw_down(void);

// CPU clocks. Set them before cyw_run(); they also apply to later starts. Clocks above the default
// are overclocking, tested on two boards at room temperature.
//
// Wi-Fi CPU: default 96 MHz; 120, 137, 160 and 192 MHz worked. Available clocks are 960 / n MHz;
// other values are rounded up to the next one. Changing the clock of a running chip power-cycles
// it, so programs must be loaded again. Above 96 MHz the radio oscillator has more phase noise: 2.5
// instead of 1.4 degrees within 3.2 us.
int cyw_wifi_set_mhz(uint32_t mhz);
// Bluetooth CPU: default 48 MHz; 24 to 120 MHz worked. Can be changed while its program runs, but
// not during a DMA copy; cyw_dma_start() is not available above 48 MHz. Has no effect on the
// Bluetooth firmware, which sets its clock itself.
int cyw_bt_set_mhz(uint32_t mhz);

// Read by cyw_up(): bits 15:0 = 43439, bits 19:16 = revision
uint32_t cyw_chip_id(void);

// The three chip pins, including the board LED. They work whenever the chip is powered, with or
// without a program. cyw_chip.h has the same functions; control each pin from one side only.
enum {
    CYW_LED = 0,        // output: the LED on the board
    CYW_SMPS_MODE = 1,  // output: high = less ripple on 3.3 V, low = saves power
    CYW_USB_POWER = 2,  // input: high = the board is powered from USB
};
void cyw_pin_out(uint32_t pin, bool high);
bool cyw_pin_in(uint32_t pin);

// ---- Only with cyw_wifi -------------------------------------------------------------------------

uint32_t cyw_wifi_free(void);   // free firmware memory in bytes, initially about 240 KB
extern uint32_t cyw_wifi_base;  // address of the program, 0 = none

// ---- Memory and registers of the chip -----------------------------------------------------------

// Any address and length, also while a program runs. Exception: accessing Bluetooth RAM while a
// program runs on the Bluetooth CPU can hang the bus.
void cyw_read(uint32_t address, void *to, size_t bytes);
void cyw_write(uint32_t address, const void *from, size_t bytes);

// Single register or word; names are in cyw/regs.h. ROM, PHY and radio registers are accessible
// only from a program on the chip.
uint32_t cyw_r32(uint32_t address);
uint16_t cyw_r16(uint32_t address);
void cyw_w32(uint32_t address, uint32_t value);
void cyw_w16(uint32_t address, uint16_t value);

// Reports errors of the access functions above: returns CYW_E_BUS if any access since the last
// check failed. Accessing a block in reset, such as the MAC before cyw_radio_start(), blocks the
// bus, and all reads return stale data until cyw_up(). Accesses to unmapped addresses are not
// detected. Calls and shared variables perform this check automatically.
int cyw_bus_error(void);

#ifdef __cplusplus
}
#endif
