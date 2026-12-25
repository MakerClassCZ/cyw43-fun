// ESP-NOW with the normal Wi-Fi firmware of pico-sdk: short messages between a Pico W and ESP32
// boards, without a network or next to one. Not encrypted. Up to 250 bytes, as in version 1.
//
// Take espnow.c and this file, and add the line with --wrap from CMakeLists.txt.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { ESPNOW_MOST = 250 };

typedef struct {
    uint8_t from[6];
    int8_t dbm;
    uint8_t bytes;
    bool proven;  // came encrypted with the key of this sender. False: anybody can have sent it,
                  // also under this address. Always false here, see examples/espnow_bare
    uint8_t data[ESPNOW_MOST];
} espnow_t;

enum {
    ESPNOW_OK = 0,
    ESPNOW_NO_ACK = -1,   // sent several times, nobody answered
    ESPNOW_TIMEOUT = -2,  // the firmware did not say how it ended
    ESPNOW_BAD = -3,      // too long, or the firmware refused it
};

extern const uint8_t espnow_all[6];  // to everybody: nobody acknowledges that

// After cyw43_arch_enable_sta_mode(). Without a network it listens on this channel, 1 to 13. In a
// network the channel is that of the network, whatever you say here, and the other side has to be
// there too: call it again after joining, with 0. Switches power saving off, or messages get lost.
// Returns the channel.
uint32_t espnow_start(uint32_t channel);

// Waits until the other side has acknowledged it, about 2 to 4 ms, or up to 100 ms if nobody
// does. ESPNOW_NO_ACK can also mean that it arrived and only the answer got lost. Not from an
// interrupt or a callback.
int espnow_send(const uint8_t to[6], const void *data, uint32_t bytes);

// The next message that has come; false = none. Up to 8 wait, more are lost and counted
bool espnow_receive(espnow_t *m);
extern volatile uint32_t espnow_lost;
