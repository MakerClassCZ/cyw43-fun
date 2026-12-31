// SPDX-License-Identifier: MIT
// ExpressLRS 3.x packets (8 bytes) and the hopping of the transmitter. Plain C, also runs on a PC.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    ELRS_CHANNELS = 80,  // channel k is at 2400.4 + k MHz
    ELRS_SYNC_CHANNEL = 41,
    ELRS_PLACES = 240,  // of the hop order
    ELRS_ORDERS = 128,  // the part of the binding ID that is never sent has 7 bits that matter
    ELRS_RATE_250 = 6,
};

typedef enum { ELRS_WAIT, ELRS_HUNT, ELRS_FOLLOW } elrs_state_t;

// Was a packet sent on the channel it was heard on? A near transmitter leaks into others
typedef enum { ELRS_HERE, ELRS_UNSURE, ELRS_AWAY } elrs_from_t;

typedef struct {
    uint16_t channel[12];  // 1 to 4: 0 to 1023; 5: 0 or 1; 6 to 12: position 0 to 127
    uint16_t seen;         // bit k: channel k + 1 was received
} elrs_sticks_t;

typedef struct {
    elrs_state_t state;
    // where and when the next packet comes, set by elrs_wait() and elrs_next()
    uint8_t channel;
    uint32_t time;  // in units of the caller, wraps
    // the transmitter
    uint8_t id[3];  // the last three bytes of the binding ID
    bool hybrid;
    uint8_t ratio, place, n;  // telemetry ratio code, place in the hop order, packet counter
    elrs_sticks_t sticks;
    uint32_t packets, expected, syncs, missing;  // missing: slots since the last packet
    uint32_t last[4];                            // bit k: the packet k slots ago came
    // private
    uint32_t period;
    bool heard;          // in this place
    uint32_t elsewhere;  // places with packets since the last one on ELRS_SYNC_CHANNEL
    uint8_t weight[ELRS_ORDERS];
    uint8_t order[ELRS_ORDERS][ELRS_PLACES];
    bool have_orders;
} elrs_t;

// slot: n % 4 + 1 for stick packets in Wide mode, else 0
bool elrs_check(const uint8_t p[8], const uint8_t id[3], uint32_t slot);
void elrs_seal(uint8_t p[8], const uint8_t id[3], uint32_t slot);  // writes the checksum
void elrs_make_order(const uint8_t id[4], uint8_t order[ELRS_PLACES]);

// Back to the start: listen on ELRS_SYNC_CHANNEL until elrs_sync() returns true
void elrs_wait(elrs_t *e);
// Tries a packet as SYNC, which starts at `time`. period: from packet to packet
bool elrs_sync(elrs_t *e, const uint8_t p[8], uint32_t time, uint32_t period);
// Goes on to the next slot in which the transmitter sends
void elrs_next(elrs_t *e);
// The first packet after a pause for telemetry comes later: 60 us were measured
bool elrs_late(const elrs_t *e);
// What came in the slot: a packet and its time, or p = NULL. Returns true if the packet is good.
bool elrs_result(elrs_t *e, const uint8_t *p, uint32_t time, elrs_from_t from);
int elrs_quality(const elrs_t *e);  // packets received of the last 100, in %
