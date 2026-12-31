// SPDX-License-Identifier: MIT
// Types shared by the chip and the Pico
#pragma once
#include <stdint.h>
#include "elrs.h"

typedef struct {  // what came in one packet slot
    uint32_t ms;
    uint8_t channel, place, n;
    uint8_t good;       // 1 = the checksum is right
    uint8_t packet[8];  // as decoded, also if it is wrong
    int16_t dbm;        // of the signal, or about the noise if there was none
    int16_t quality;    // see lora.h, negative if it leaked in from another channel
} slot_t;

typedef struct {     // every 20 ms
    uint32_t state;  // elrs_state_t
    uint32_t channel, place, ratio, hybrid;
    elrs_sticks_t sticks;
    uint32_t packets, expected, syncs, starts;  // starts: times a transmitter was found
    int32_t percent, dbm, offset_hz;
    uint32_t missing;  // slots since the last packet
    uint32_t windows;  // of the search, shows that it runs
    uint32_t late;     // slots or windows dropped because the CPU was too slow
    int32_t behind;    // the furthest behind so far, in samples of 25 ns
    uint32_t untuned;  // times the oscillator did not reach a channel
    uint32_t others;   // packets of the right kind that are not from this transmitter
} status_t;
