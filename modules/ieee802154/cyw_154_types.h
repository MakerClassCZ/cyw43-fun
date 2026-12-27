// IEEE 802.15.4 types shared by the chip and the Pico
#pragma once
#include <stdint.h>

// data[0] = length including the checksum, followed by the frame in over-the-air byte order
typedef struct {
    uint32_t ms;        // reception time, cyw_time_ms()
    uint32_t us;        // end of the last DSSS chip, cyw_time_us()
    int32_t dbm;        // signal strength, see cyw_radio_dbm()
    uint32_t level;     // signal power, in the same unit as noise
    uint32_t noise;     // noise power
    uint32_t errors;    // incorrect DSSS chips; up to a few hundred can be corrected
    uint32_t answered;  // first byte of the acknowledgement sent, or 0
    uint8_t data[128];
} cyw_154_heard_t;

typedef struct {
    uint32_t ok;      // sent, and acknowledged if requested by the frame
    uint32_t tries;   // number of transmissions
    uint32_t busy;    // number of times the channel was busy
    uint32_t failed;  // 1 = the channel was never free, 2 = invalid length
    int32_t dbm;  // signal strength of the acknowledgement
    uint32_t level, noise;
    uint8_t answer[8];  // the acknowledgement, same format as data above
} cyw_154_sent_t;

typedef struct {
    uint32_t good, bad, acks, sent;
    uint32_t no_start;   // false frame starts
    uint32_t behind;     // frames dropped because the CPU was too slow; happens with a strong
                         // neighbouring signal, and nearly all of them are noise
    uint32_t late;       // transmit segments sent late; the frame is corrupted
    uint32_t beside;     // frames of a channel 10 MHz away
    uint32_t twice;      // symbols that needed a second decoding pass
    uint32_t cancelled;  // symbols decoded after cancelling a neighbouring signal
} cyw_154_count_t;
