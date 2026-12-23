// The 2.4 GHz receiver of the CYW43439 without the Wi-Fi firmware: starts it with the code in the
// chip's ROM, tunes, sets the gain and records raw samples. Receive only, nothing here transmits.
// Add RADIO to cyw_add_program().
#pragma once
#include "cyw_chip.h"
#include "rom.h"
extern uint32_t cyw_phy[];  // first argument of the ROM functions named "phy"

// Is this the ROM the addresses in rom.h were read from? Also turns the ROM patches off.
bool cyw_rom_ok(void);
// CYW_OK, CYW_E_ROM or CYW_E_RADIO. Leaves the receiver on channel 6 with automatic gain. About 10 ms.
int cyw_radio_start(void);

// us until the oscillator locked, or CYW_E_TUNE. Reception was checked from 2390 to 2500
int cyw_tune(uint32_t mhz);

enum { CYW_GAIN_MAX = 32 };  // 3 dB a step, about -8 to 88 dB

void cyw_gain(uint32_t step);
void cyw_gain_auto(void);
uint32_t cyw_power(uint32_t count);  // 16 * mean of I*I + Q*Q over count samples (up to 65535). 0 =
                                     // less than it can resolve: use more gain or more samples

// The antenna is shared. While Wi-Fi has it (after cyw_radio_start()), the Bluetooth firmware hears
// but is not heard. While Bluetooth has it, this receiver gets 23 dB less.
static inline void cyw_antenna(bool wifi) {
    REG16(MAC_ANT_A) = (REG16(MAC_ANT_A) & ~MAC_ANT_A_WIFI_M) | (wifi ? MAC_ANT_A_WIFI_M : 0);
    REG16(MAC_ANT_B) = (REG16(MAC_ANT_B) & ~MAC_ANT_B_WIFI_M) | (wifi ? MAC_ANT_B_WIFI_M : 0);
}

// Samples: a ring of 8192 at 20 MS/s, 410 us. One word each: I in bits 12:0, Q in bits 28:16, both
// signed. I + jQ: signals above the tuned frequency turn forwards. Even within 1 dB up to
// 9 MHz to both sides, except the middle: 3 dB less at 0.5 MHz from it, 5 dB at 0.3.
enum { CYW_RING = 8192, CYW_NO_EVENT = 0 };

void cyw_capture(uint32_t event, uint32_t after);  // runs round and round; stops `after` samples
                                                   // after the event. Events: docs/registers.md
bool cyw_capture_busy(void);
void cyw_capture_stop(void);                              // the samples may only be read after this
uint32_t cyw_capture_oldest(void);                        // position in the ring, 0 to 8191
void cyw_samples(uint32_t at, uint32_t n, uint32_t *to);  // about 17 cycles a sample; wraps

static inline int cyw_i(uint32_t w) {
    return (int32_t)(w << 19) >> 19;
}

static inline int cyw_q(uint32_t w) {
    return (int32_t)(w << 3) >> 19;
}
