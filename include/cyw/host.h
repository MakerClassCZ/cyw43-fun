// Host side, runs in the RP2040 or RP2350: power, memory, and your own programs in the CYW43439
// instead of the Wi-Fi firmware. Functions that return int give CYW_OK (0) or a cyw_err_t.
//
// Or next to the Wi-Fi firmware, with the CMake library cyw_wifi in place of cyw_host: then
// pico_cyw43_arch owns the chip, call cyw43_arch_init() and cyw43_arch_enable_sta_mode() first.
// cyw_up(), cyw_down() and the functions for the Bluetooth CPU do not exist there.
//
//     cyw_check(cyw_run(&chip));     // chip = the name in cyw_add_program()
//     cyw_check(chip_blink(100));    // a function of the program, see CYW_CALL() in cyw_chip.h
//     cyw_print_log();
//
// Do not use cyw_host together with pico_cyw43_arch, both drive the same pins. There are no locks:
// call it from one core, and not from interrupts.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cyw/error.h"  // CYW_OK, CYW_E_TIMEOUT and so on
#ifdef __cplusplus
extern "C" {
#endif

const char *cyw_strerror(int err);  // also for errors a function of the program returns

// Goes on only if err is CYW_OK. Otherwise it stays here and prints the error, and what the
// programs printed, every second.
void cyw_check(int err);

// ---- Programs -----------------------------------------------------------------------------------

// Loads a program from cyw_add_program(), starts it and waits for the end of its cyw_setup(). Its
// variables start as in any C program, big arrays with zeros. Switches the chip on if it is off.
// After a crash or a hang cyw_run() starts the program again; if that fails, use cyw_up().
//
// Programs built with BT go to the Bluetooth CPU, once after each cyw_up(). One program of each kind
// can run at the same time.
//
// With cyw_wifi: cyw_run() takes the memory from the Wi-Fi firmware. Start a large program early,
// before or right after you join a network. After a crash Wi-Fi goes on. If the program hangs, only
// cyw43_arch_deinit() and cyw43_arch_init() help.
typedef struct cyw_program cyw_program_t;
int cyw_run(const cyw_program_t *program);

// Ends a program. With cyw_wifi it waits until cyw_loop() returns and gives the memory back; without,
// the memory keeps its content. A program on the Bluetooth CPU only ends with cyw_up() or cyw_down().
int cyw_stop(const cyw_program_t *program);

// Prints what the programs wrote with printf() since the last time, each line with the name of the
// program, and if one crashed, the source line. Call it now and then, for example in the main loop.
void cyw_print_log(void);

// How long the functions of a program wait for the end, 1000 at first; 0 = no limit
void cyw_set_timeout(const cyw_program_t *program, uint32_t ms);

// After a function with _start:
//     chip_work_start(5);
//     while (!cyw_ready(&chip)) draw();       // or cyw_wait(&chip, 20000)
//     int e = chip_work_wait(&result);
// Ready also means that there is nothing to wait for, because the program crashed or does not run.
// cyw_wait() waits with a time limit of its own. After CYW_E_TIMEOUT you can wait again.
bool cyw_ready(const cyw_program_t *program);
int cyw_wait(const cyw_program_t *program, uint32_t ms);

// ---- Power, only with cyw_host ------------------------------------------------------------------

// Switches the chip off and on, takes 0.08 s. It also cures a program that hangs. You do not need it
// at first, cyw_run() does the same if the chip is off.
int cyw_up(void);
void cyw_down(void);

// The clocks of the two CPUs. Set them before cyw_run(); they stay for every later start too. More than
// the normal clock is overclocking: it worked on the two boards tested, at room temperature.
//
// Wi-Fi CPU: 96 is normal, 120, 137, 160 and 192 worked. Possible are 960 / n, else it takes the next
// higher one. If the chip is on, a new clock switches it off and on, and the programs are gone.
// Above 96 the oscillator of the radio is less steady: 2.5 instead of 1.4 degrees within 3.2 us.
int cyw_wifi_set_mhz(uint32_t mhz);
// Bluetooth CPU: 48 is normal, 24 to 120 worked. Also while its program runs, but not
// during a cyw_dma_start(), which refuses to work above 48. Not for the Bluetooth firmware, that has a
// clock of its own.
int cyw_bt_set_mhz(uint32_t mhz);

// Read by cyw_up(): bits 15:0 = 43439, bits 19:16 = revision
uint32_t cyw_chip_id(void);

// The three pins of the chip. The LED of the board hangs on the chip, not on the Pico. They work
// when the chip is on, with or without a program in it. A program has the same two functions in
// cyw_chip.h: let only one side use a pin.
enum {
    CYW_LED = 0,        // output: the LED on the board
    CYW_SMPS_MODE = 1,  // output: high = less ripple on 3.3 V, low = saves power
    CYW_USB_POWER = 2,  // input: high = the board is powered from USB
};
void cyw_pin_out(uint32_t pin, bool high);
bool cyw_pin_in(uint32_t pin);

// ---- Only with cyw_wifi -------------------------------------------------------------------------

uint32_t cyw_wifi_free(void);   // bytes the firmware has left, about 240 KB at first
extern uint32_t cyw_wifi_base;  // where the program is, 0 = none

// ---- Memory and registers of the chip -----------------------------------------------------------

// Also while a program runs. Any address and length. Not the memory of a running program on the
// Bluetooth CPU, that can stop the bus.
void cyw_read(uint32_t address, void *to, size_t bytes);
void cyw_write(uint32_t address, const void *from, size_t bytes);

// One register or word; names are in cyw/regs.h. The ROM, the PHY and the radio can only be reached
// by a program in the chip.
uint32_t cyw_r32(uint32_t address);
uint16_t cyw_r16(uint32_t address);
void cyw_w32(uint32_t address, uint32_t value);
void cyw_w16(uint32_t address, uint16_t value);

// The functions above cannot return an error. One access to a block in reset, such as the MAC before
// cyw_radio_start(), and the bus stays blocked: every read gives an old value until cyw_up(). Then this
// returns CYW_E_BUS. It is about all accesses since the last time. An address where nothing lives is
// not noticed. Calls and variables check it themselves.
int cyw_bus_error(void);

#ifdef __cplusplus
}
#endif
