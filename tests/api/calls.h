// Types that both sides use
#pragma once
#include <stdint.h>
enum { WORDS = 300, LINES = 8 };
typedef struct {
    uint8_t kind;
    uint32_t number;
    char text[21];
    float f;
} question_t;
typedef struct {
    uint64_t sum;
    int16_t minus;
    char text[21];
} answer_t;
