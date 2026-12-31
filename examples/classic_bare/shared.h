// What the two CPUs of the chip and the Pico share. It lies in the RAM of the Wi-Fi CPU, the only
// one that all three can access while the programs run.
#pragma once
#include <stdint.h>

typedef struct {
    uint32_t address[2];    // of the device, 6 bytes, the lowest first; set before classic_start()
    char name[32];          // ends with 0
    uint32_t device_class;  // what kind of device a search shows
    uint32_t connected;     // 1 = a computer or a phone is connected
    uint32_t found, connections, echoes;  // since the start: answers to a search, connections, echoes
    uint32_t packets, bad;  // received in connections; bad: with a wrong checksum
} classic_shared_t;
