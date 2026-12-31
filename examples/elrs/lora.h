// SPDX-License-Identifier: MIT
// LoRa receiver for ExpressLRS packets, without LoRa header and checksum. Plain C with integers,
// also runs on a PC, see test/.
//
// It works on windows of N = 2^SF complex samples, one per chip (1 / 812.5 kHz). After each window
// it says where the next one starts, so the caller must be able to move by parts of a chip.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { LORA_MAX = 128, LORA_SYMBOLS = 22, LORA_Q = 256 };  // positions: 256 = one chip

typedef struct {
    int16_t i, q;
} iq_t;

typedef struct {
    uint8_t sf, preamble, extra, payload, check_bits;  // up-chirps before and after the sync word
} lora_rate_t;

typedef enum {
    LORA_SEARCH,
    LORA_FIRST,
    LORA_ALIGN,
    LORA_DOWN,
    LORA_EXTRA,
    LORA_PAYLOAD,
    LORA_DONE,
    LORA_LOST
} lora_state_t;

typedef struct {
    lora_rate_t rate;
    lora_state_t state;
    int offset;         // of the carrier, 1/256 of a bin (B / N)
    bool inverted;      // I/Q inversion of the packet
    bool away;          // an expected packet is on another carrier: it leaks in from a near channel
    int quality;        // 16 * peak / mean of the payload spectra, 16 to 20 = noise
    int strength;       // mean height of the payload peaks, 8 * N / 64 * amplitude of the samples
    uint8_t packet[8];  // after LORA_DONE
    int margin;         // of the worst codeword; 0 = a tie
    // private
    bool known, late, near;  // the packet was expected, maybe late; the windows are aligned
    int windows, run[2], bin[2], found, sum, sums, down[2];
    int table_offset;
    iq_t up[LORA_MAX], other[LORA_MAX];
    uint16_t amp[LORA_MAX], total[LORA_MAX];
    uint32_t mean;
    int16_t soft[8 * LORA_MAX / 4];
    int bits;
} lora_t;

void lora_init(lora_t *l, const lora_rate_t *rate);
// Searches for a packet with either inversion
void lora_search(lora_t *l);
// A packet starts with the next window, within half a symbol. offset and inverted are known.
// late: it may also come up to one symbol later, then the sync word tells which symbol is which
void lora_expect(lora_t *l, int offset, bool inverted, bool late);
// Takes the next window. Returns the distance from its start to the start of the next one, in 1/256
// of a chip. The state tells whether a packet is complete (LORA_DONE) or was not there (LORA_LOST).
int lora_window(lora_t *l, const iq_t *x);
