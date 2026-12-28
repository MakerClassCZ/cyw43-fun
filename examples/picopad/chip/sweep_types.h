#pragma once
#include <stdint.h>

enum { STEPS = 160 };  // at most

typedef struct {
    uint32_t number;       // of the setting it belongs to
    uint32_t us;           // time it took
    uint16_t mean[STEPS];  // power at each step, 16 * (I * I + Q * Q), 0 = could not tune
    uint16_t peak[STEPS];
} sweep_t;
