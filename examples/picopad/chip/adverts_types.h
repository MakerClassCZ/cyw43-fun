#pragma once
#include <stdint.h>

typedef struct {
    uint8_t address[6];
    uint8_t type;  // first byte of the packet
    uint8_t length, channel, gain;
    uint16_t level;  // mean magnitude of the signal
    uint8_t data[31];
    uint8_t unused;
} advert_t;

typedef struct {
    uint32_t bursts;     // looked at
    uint32_t found;      // with the address of advertisements
    uint32_t good, bad;  // by their checksum
} advert_count_t;
