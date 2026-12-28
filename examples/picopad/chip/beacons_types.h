#pragma once
#include <stdint.h>

enum { OPEN = 0, WEP = 1, WPA = 2, WPA2 = 4, WPA3 = 8, ENTERPRISE = 16, OWE = 32 };

typedef struct {
    uint8_t bssid[6];
    uint8_t channel, length;  // of the name
    char name[32];
    uint8_t security;  // the names above, added up
    int8_t dbm;
    uint8_t unused[2];
} beacon_t;

typedef struct {
    uint32_t good, bad;  // beacons by their checksum
    uint32_t channel;    // now
} beacon_count_t;
