#pragma once
#include <stdint.h>

enum { SAMPLES = 256 };

typedef struct {  // 256 us
    uint32_t number;
    uint8_t iq[2 * SAMPLES];  // I, Q, I, Q ...; 127.5 = 0
} block_t;

typedef struct {
    uint32_t blocks;
    uint32_t late;    // times it was too slow and left samples out
    uint32_t lost;    // blocks the Pico did not take in time
    uint32_t behind;  // the furthest behind so far, of 8192 samples
} health_t;
