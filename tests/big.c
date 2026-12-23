// A program whose variables cover the place where the stack of a small program was
#include "cyw_chip.h"

static uint32_t big[25000];

CYW_CALL(uint32_t, count, uint32_t n) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < n && i < 25000; i++)
        sum += ++big[i];
    return sum;
}
