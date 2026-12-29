// How much the radio channel changes, from its responses. Integers only
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { MOTION_WINDOW = 100, MOTION_BANDS = 26 };  // responses, pairs of subcarriers

void motion_reset(void);

// h: I and Q of 52 subcarriers. true = there is a result, after MOTION_WINDOW responses and then
// after each: the change of the strength within the window, in 1/100 %
bool motion_add(const int16_t h[104], uint32_t *change);
