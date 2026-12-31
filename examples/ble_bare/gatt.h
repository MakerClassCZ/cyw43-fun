// The services of the device and the attribute protocol (ATT) that reads and writes them
#pragma once
#include <stdint.h>
#include "shared.h"

enum { ATT_MTU = 23 };

extern volatile ble_shared_t *shared;

// Handles a request and writes the answer, up to ATT_MTU bytes. Returns its length, 0 = no answer.
uint32_t att_request(const uint8_t *request, uint32_t bytes, uint8_t *answer);
