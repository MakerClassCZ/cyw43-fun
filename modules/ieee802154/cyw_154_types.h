// What the chip and the Pico tell each other about IEEE 802.15.4 frames
#pragma once
#include <stdint.h>

// data[0] = length with the checksum, then the frame as it was on the air
typedef struct {
    uint32_t ms;        // when, cyw_time_ms()
    uint32_t us;        // when its last chip ended, cyw_time_us()
    int32_t dbm;        // strength, see cyw_radio_dbm()
    uint32_t level;     // the same as a power, compare it with
    uint32_t noise;     // the power of the noise
    uint32_t errors;    // chips that did not fit; up to a few hundred can be repaired
    uint32_t answered;  // the first byte of the acknowledgement that was sent, or 0
    uint8_t data[128];
} cyw_154_heard_t;

typedef struct {
    uint32_t ok;      // sent, and acknowledged if the frame asks for it
    uint32_t tries;   // times on the air
    uint32_t busy;    // times the channel was in use
    uint32_t failed;  // 1 = the channel was never free, 2 = bad length
    int32_t dbm;  // of the acknowledgement
    uint32_t level, noise;
    uint8_t answer[8];  // the acknowledgement, data as above
} cyw_154_sent_t;

typedef struct {
    uint32_t good, bad, acks, sent;
    uint32_t no_start;   // looked like the start of a frame, but was none
    uint32_t behind;     // given up, the CPU was too slow: under a strong neighbour, and nearly
                         // always noise that looked like a frame
    uint32_t late;       // pieces sent late: that frame is broken
    uint32_t beside;     // belonged to a channel 10 MHz away
    uint32_t twice;      // symbols that needed the second look
    uint32_t cancelled;  // symbols that a neighbour was taken away from
} cyw_154_count_t;
