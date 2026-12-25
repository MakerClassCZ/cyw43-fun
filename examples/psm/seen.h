#pragma once
#include <stdint.h>

typedef struct {
    uint32_t peak;     // largest |I| + |Q| in 100 ms
    uint32_t windows;  // of 256 looks each
} seen_t;
