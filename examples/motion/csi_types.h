#pragma once
#include <stdint.h>

typedef struct {
    uint8_t to[6], from[6];  // the access point, this board
    uint32_t channel;        // 1 to 13
    int32_t dbm;
    uint32_t gain;  // step of the receiver
    uint32_t us;    // from question to question
} csi_setup_t;

typedef struct {
    uint32_t us;     // cyw_time_us()
    int32_t hz;      // carrier offset to the access point
    int16_t h[104];  // I and Q of the subcarriers -26 .. -1, 1 .. 26
} csi_t;

typedef struct {
    uint32_t questions, answers;
} csi_count_t;
