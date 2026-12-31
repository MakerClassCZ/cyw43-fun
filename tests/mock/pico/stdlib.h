#pragma once
#include <stdint.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define sleep_us(us) ((void)0)
#define sleep_ms(ms) ((void)0)
static inline uint32_t time_us_32(void) {
    static uint32_t now;
    return ++now;
}
#define time_us_64 time_us_32
