// What the chip and the Pico tell each other about Wi-Fi frames
#pragma once
#include <stdint.h>

enum { WMAC_MOST = 1552 };  // 1500 of IP, 24 + 8 of headers, 16 of encryption

typedef struct {
    uint16_t bytes;  // without the checksum
    int8_t dbm;      // strength
    uint8_t opened;  // by the chip with the key of this number, and the proof was right; 0 = not
    uint8_t data[WMAC_MOST];  // from the frame control on
} wmac_frame_t;

typedef struct {
    uint32_t good, bad;     // frames of everybody by their checksum or proof
    uint32_t acknowledged;  // answered, they were for us
    uint32_t again;         // came a second time, not given to the Pico
    uint32_t missing;       // the DMA did not bring it
    uint32_t sent;          // times on air
} wmac_count_t;
