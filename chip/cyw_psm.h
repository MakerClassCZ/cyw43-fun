// The PSM: a third processor in the chip, the controller inside the MAC. It is a 16-bit one, does
// one instruction a cycle at the clock of the Wi-Fi CPU, and reaches the samples of the radio and
// the registers of the MAC much faster than that CPU does. It is worth it where much is read and
// little comes out. docs/psm.md has its language, and how long things take.
//
//     cyw_add_program(chip SOURCES chip.c RADIO PSM peak.psm)
//
//     #include "cyw_psm.h"
//     #include "peak.psm.h"                      // made from peak.psm: peak_psm[], peak_LIMIT
//     cyw_radio_start();                         // the PSM needs it
//     cyw_psm_load(peak_psm, sizeof peak_psm);
//     cyw_psm_put(peak_LIMIT, 100);              // LIMIT = [2] in peak.psm
//     cyw_psm_start();
//
// There is one PSM, so one program at a time. Use these functions from one place, not from
// cyw_loop() and an interrupt at once.
#pragma once
#include "cyw_radio.h"

enum { CYW_PSM_SHARED = 4096 };  // 16-bit words of the memory that both sides see

// Stops the program before, puts this one in and sets the shared memory to 0. CYW_OK,
// CYW_E_TOO_BIG (8192 instructions fit) or CYW_E_RADIO: no cyw_radio_start() yet
int cyw_psm_load(const uint32_t *program, uint32_t bytes);
// Runs it from its first instruction, also again after cyw_psm_stop(). REPORT is 0 then
void cyw_psm_start(void);

// The bus of the MAC can hang for good when the PSM is stopped while it reads samples. So these two
// ask the program first, and it rests at a good moment, see .rest in docs/psm.md.
// Pause before you send or change the capture, too. False: it did not rest within 1 ms.
// Without a running program it is true at once, so code that sends needs no question.
bool cyw_psm_pause(void);
void cyw_psm_resume(void);
void cyw_psm_stop(void);  // for good; a program that never rests is stopped where it is

// The register REPORT of the program. The quickest way to see that something is new: count there.
// 0 before the first cyw_psm_load(), so cyw_loop() may ask at any time
uint32_t cyw_psm_report(void);

// Shared memory, after cyw_psm_load(). Address in 16-bit words. The PSM may lose a cycle meanwhile
void cyw_psm_put(uint32_t at, uint32_t value);
uint32_t cyw_psm_get(uint32_t at);
void cyw_psm_write(uint32_t at, uint32_t n, const uint16_t *from);
void cyw_psm_read(uint32_t at, uint32_t n, uint16_t *to);
