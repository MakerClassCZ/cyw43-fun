// What the two CPUs of the chip and the Pico share. It lies in the RAM of the Wi-Fi CPU, the only
// one that all three can access while the programs run.
#pragma once
#include <stdint.h>

#define LINK_PART 48u    // bytes in one packet, a multiple of 4
#define LINK_RING 8192u  // bytes, a power of 2: the counters below overflow after 50 hours

typedef struct {
    uint32_t central;  // set before audio_link_start(): 1 = this board calls, 0 = it is called
    uint32_t adapt;    // set on the central: 1 = leave out channels with losses
    uint32_t led;      // 1 = on
    uint32_t connected, connections;
    uint32_t frames, lost, damaged;  // lost: nothing heard, damaged: wrong checksum
    uint32_t packets, again;         // sent for the first time, repeated
    uint32_t gaps;                   // packets missing in the numbering: must stay 0
    uint32_t channels, map[3];       // in use, one bit for each of 79
    uint32_t in, out;                // bytes to send: put in by the Pico, taken out by the chip
    uint32_t got;                    // bytes received
    uint8_t send[LINK_RING], hear[LINK_RING];  // byte n is at n % LINK_RING
} link_t;
