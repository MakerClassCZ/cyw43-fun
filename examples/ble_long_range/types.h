// Types shared by the chip and the Pico
#pragma once
#include <stdint.h>

enum {
    LR_MAX = 257,   // header and payload of a packet
    LR_DATA = 245,  // data in an advertisement
};

typedef struct {
    uint32_t ms;      // reception time, cyw_time_ms()
    int16_t dbm;      // signal strength, see cyw_radio_dbm()
    uint8_t channel;  // Bluetooth channel, 0 to 39
    uint8_t s;        // 8 = 125 kb/s, 2 = 500 kb/s
    int16_t khz;      // carrier offset of the sender
    uint16_t length;
    uint8_t pdu[LR_MAX];
} lr_packet_t;

typedef struct {
    uint8_t channel;     // of the data, 0 to 36
    uint8_t s;           // 8 or 2
    uint8_t address[6];  // in display order; the two highest bits of address[0] must be set
    uint8_t length;
    uint8_t data[LR_DATA];
} lr_advertisement_t;

typedef struct {
    uint32_t synced;  // packets started
    uint32_t good, bad;
    uint32_t behind;    // the CPU was too slow
    uint32_t followed;  // pointers to a packet on another channel
    uint32_t caught;    // packets received there
    uint32_t sent;
    uint32_t late;  // transmit segments sent late; the packet is corrupted
} lr_count_t;
