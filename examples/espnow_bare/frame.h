// What the chip and the Pico tell each other about Wi-Fi frames
#pragma once
#include <stdint.h>

enum { WLAN_MOST = 320, WLAN_KEYS = 6 };

typedef struct {
    uint32_t us;     // when it ended, cyw_time_us()
    uint16_t bytes;  // without the checksum
    uint8_t rate;    // first byte of the PLCP header: 10, 20, 55, 110 = 1 to 11 Mb/s, others OFDM
    int8_t dbm;      // strength
    uint8_t proven;  // 1 = it was encrypted with the key of its sender
    uint8_t data[WLAN_MOST];  // from the frame control on
} wlan_frame_t;

typedef struct {
    uint32_t good, bad;     // frames of everybody by their checksum
    uint32_t acknowledged;  // answered, they were for us
    uint32_t again;         // came a second time, not given to the Pico
    uint32_t sent;          // times on air
    uint32_t wrong_key;     // for us, but not readable with the key of the sender
} wlan_count_t;

typedef struct {
    uint8_t address[6];  // zeros = this place is free
    uint8_t key[16];
    uint8_t first[6];  // number before the first frame. Never the same number twice with one key
} wlan_key_t;
