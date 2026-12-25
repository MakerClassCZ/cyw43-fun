// What examples/espnow_bare has on top of espnow.h
#pragma once
#include <stdbool.h>
#include <stdint.h>

void espnow_address(uint8_t a[6]);  // of this board

// From now on messages to and from this board are encrypted, as with esp_now_set_pmk() and the lmk
// of esp_now_add_peer() on an ESP32. lmk = NULL ends it. For up to 6 boards, false = no place left.
// After espnow_start(). As on the ESP32, an old message that somebody sends again is not noticed,
// and messages to everybody are never encrypted: look at `proven` of a message before you trust it
bool espnow_key(const uint8_t to[6], const uint8_t pmk[16], const uint8_t lmk[16]);
