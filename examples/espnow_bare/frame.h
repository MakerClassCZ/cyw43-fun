// What the chip and the Pico tell each other about Wi-Fi frames
#pragma once
#include <stdint.h>

enum { WLAN_MOST = 300 };

typedef struct {
    uint32_t us;     // when it ended, cyw_time_us()
    uint16_t bytes;  // without the checksum
    uint8_t rate;    // first byte of the PLCP header: 10, 20, 55, 110 = 1 to 11 Mb/s, others OFDM
    uint8_t unused;
    uint8_t data[WLAN_MOST];  // from the frame control on
} wlan_frame_t;

typedef struct {
    uint32_t good, bad;     // frames of everybody by their checksum
    uint32_t acknowledged;  // answered, they were for us
    uint32_t again;         // came a second time, not given to the Pico
    uint32_t sent;          // times on air
} wlan_count_t;
