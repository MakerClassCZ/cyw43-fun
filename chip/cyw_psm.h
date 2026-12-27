// Loads and controls programs on the PSM, the 16-bit controller inside the Wi-Fi MAC. It executes
// one instruction per cycle at the Wi-Fi CPU clock and accesses radio samples and MAC registers
// much faster than the CPU. It suits tasks that read many samples and produce little output.
// docs/psm.md describes the assembly language and instruction timing.
//
//     cyw_add_program(chip SOURCES chip.c RADIO PSM peak.psm)
//
//     #include "cyw_psm.h"
//     #include "peak.psm.h"                      // generated from peak.psm: peak_psm[], peak_LIMIT
//     cyw_radio_start();                         // required by the PSM
//     cyw_psm_load(peak_psm, sizeof peak_psm);
//     cyw_psm_put(peak_LIMIT, 100);              // LIMIT = [2] in peak.psm
//     cyw_psm_start();
//
// Only one PSM program can run at a time. These functions are not reentrant: do not call them from
// both cyw_loop() and an interrupt handler.
#pragma once
#include "cyw_radio.h"

enum { CYW_PSM_SHARED = 4096 };  // size of the memory shared with the CPU, in 16-bit words

// Stops the current program, loads a new one and clears the shared memory. Returns CYW_OK,
// CYW_E_TOO_BIG (the limit is 8192 instructions) or CYW_E_RADIO if cyw_radio_start() has not been
// called.
int cyw_psm_load(const uint32_t *program, uint32_t bytes);
// Runs the program from its first instruction and resets REPORT to 0. Also restarts it after
// cyw_psm_stop().
void cyw_psm_start(void);

// Stopping the PSM during a sample read can hang the MAC bus. cyw_psm_pause() and cyw_psm_stop()
// therefore ask the program to pause at a safe point, see .rest in docs/psm.md.
// Also pause the program before transmitting or changing the capture. cyw_psm_pause() returns false
// if the program did not pause within 1 ms, and true immediately if no program is running.
bool cyw_psm_pause(void);
void cyw_psm_resume(void);
void cyw_psm_stop(void);  // a program that does not reach .rest is stopped wherever it is

// Reads the REPORT register of the program. This is the fastest way to detect new results: let the
// program increment it. Returns 0 before the first cyw_psm_load(), so it can be called at any time.
uint32_t cyw_psm_report(void);

// Shared memory access, after cyw_psm_load(). Addresses are in 16-bit words. An access can delay
// the PSM by one cycle.
void cyw_psm_put(uint32_t at, uint32_t value);
uint32_t cyw_psm_get(uint32_t at);
void cyw_psm_write(uint32_t at, uint32_t n, const uint16_t *from);
void cyw_psm_read(uint32_t at, uint32_t n, uint16_t *to);
