// 1 Mb/s GFSK with the Wi-Fi radio, for programs in the Wi-Fi CPU at 160 MHz. Bits are in the order
// on air, a one is above the carrier.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cyw_radio.h"

enum {
    GFSK_RING =
        7200,  // samples in the ring at 40 MS/s; the other 992 of the memory are for the waveforms
    GFSK_US = 160,  // cycles
};

// deviation in kHz: 167 (nRF24, micro:bit) or 250 (Bluetooth LE)
int gfsk_start(uint32_t mhz, int dbm, uint32_t deviation);
// Faster than gfsk_start(), and the zero of the receiver is only an estimate from 25 us. When it
// returns to a channel, restore gfsk_dc_i and gfsk_dc_q
int gfsk_tune(uint32_t mhz);

// One bit in a byte. Starts at the time `at` in cycles, or as soon as it can. Returns the segments
// that were late, 0 = good
uint32_t gfsk_send(const uint8_t *bits, uint32_t n, uint32_t at);

// Searches for these 32 bits for about `us`, up to 2 of them may be wrong. The search continues
// where the last one ended. Then gfsk_bit() returns the bits that follow, or -1 if the program was
// too slow
bool gfsk_find(uint32_t sync, uint32_t us);
int gfsk_bit(void);
uint32_t gfsk_time(void);       // cycles, when the last bit from gfsk_bit() was on air
extern uint32_t gfsk_strength;  // of the last one found, for cyw_radio_dbm()

// For receivers of their own
extern int gfsk_dc_i, gfsk_dc_q;  // the zero of the receiver, * 1024
uint32_t gfsk_look(void);         // power over the last 8 us, follows the zero
extern uint32_t gfsk_noise;       // of gfsk_look() without a signal

static inline uint32_t gfsk_back(uint32_t at, uint32_t n) {  // n samples before `at`
    return at >= n ? at - n : at + GFSK_RING - n;
}
