// What the chip tells the Pico about the frames
#pragma once
#include <stdint.h>

typedef struct {
    uint32_t us;        // when its last chip ended; both channels have the same clock
    uint32_t level;     // its power
    uint32_t upper;     // 0 = from the lower channel, 1 = from the upper one
    uint8_t data[128];  // data[0] = length with the checksum, then the frame as it was on the air
} heard_t;

typedef struct {
    uint32_t good, bad, late;  // late: given up, the CPU was too slow
} count_t;
