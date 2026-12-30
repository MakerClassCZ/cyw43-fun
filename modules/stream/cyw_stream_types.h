#pragma once
#include <stdint.h>

enum { CYW_STREAM_SAMPLES = 256 };  // in a block

typedef struct {  // 256 us at 1 MS/s
    // Number of the first sample since cyw_stream_listen(), so it is also the time in us. Grows by
    // 256 per block, or by a multiple of it if blocks are missing. Wraps after 71 minutes
    uint32_t sample;
    uint32_t silent;                     // that many of them were not received and are 127 or 128
    uint8_t iq[2 * CYW_STREAM_SAMPLES];  // I, Q, I, Q ...; 127.5 = 0
} cyw_stream_block_t;

typedef struct {
    uint32_t blocks;
    uint32_t late;    // times the chip was too slow and left samples out
    uint32_t lost;    // blocks the Pico did not take in time
    uint32_t behind;  // the furthest behind so far, of 8192 samples at 40 MS/s
    uint32_t tunes;   // done for cyw_stream_tune_at()
    uint32_t gap;     // the longest one lasted that long, us
    int32_t error;    // CYW_E_TUNE: tuning failed, the stream has stopped
    int32_t slip;     // the sample clock against the CPU's while tuning, 25 ns: the largest
} cyw_stream_health_t;
