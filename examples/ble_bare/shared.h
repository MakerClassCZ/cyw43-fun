// What the two CPUs of the chip and the Pico share. It lies in the RAM of the Wi-Fi CPU, the only
// one that all three can access while the programs run.
#pragma once
#include <stdint.h>

enum { BLE_NAME = 26 };  // longest name that fits in an advertisement

typedef struct {
    uint32_t address[2];  // of the device, 6 bytes, the lowest first; set before ble_start()
    char name[28];        // ends with 0
    uint32_t led;         // 0 or 1, written by the phone or by the Pico
    int32_t temperature;  // of the chip, degrees Celsius
    uint32_t connected;   // 1 = a phone is connected
    uint32_t connections, events, missed;  // since the start; missed: events without a good packet
} ble_shared_t;
