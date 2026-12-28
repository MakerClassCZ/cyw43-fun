#pragma once
#include <stdint.h>

enum { BURST = 8192, BINS = 2048 };  // samples, 410 us; bins of a spectrum at most

typedef struct {
    uint32_t us;    // length of the recording
    uint32_t peak;  // largest |I| or |Q|, up to 4095
} burst_t;

typedef struct {
    uint32_t ffts;       // that were added up
    uint32_t peak;       // as above
    uint8_t bins[BINS];  // 20 * log10, 0 to 255
} frame_t;
