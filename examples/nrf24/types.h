// nRF24 types shared by the chip and the Pico
#pragma once
#include <stdint.h>

// Data rates, numbered as in the RF24 library
enum { NRF24_1M = 0, NRF24_2M = 1, NRF24_250K = 2 };

typedef struct {
    uint32_t ms, us;  // reception time, cyw_time_ms() and cyw_time_us()
    int32_t dbm;      // signal strength, see cyw_radio_dbm()
    uint8_t pipe, length;
    uint8_t pid;       // packet number, 0 to 3
    uint8_t noack;     // the sender does not want an acknowledgement
    uint8_t answered;  // an acknowledgement was sent
    uint8_t unused[3];
    uint8_t data[32];
} nrf24_packet_t;

typedef struct {
    uint8_t to[5];  // address in the byte order of RF24: to[0] is the last byte on air
    uint8_t length, noack, tries;
    uint32_t delay_us;  // wait for the acknowledgement; RF24 calls it ARD and has 1500
    uint8_t data[32];
} nrf24_message_t;

typedef struct {
    uint32_t ok;     // acknowledged, or sent if no acknowledgement was wanted
    uint32_t tries;  // number of transmissions
    int32_t dbm;     // signal strength of the acknowledgement
    uint32_t length;
    uint8_t data[32];  // payload of the acknowledgement
} nrf24_sent_t;

typedef struct {
    uint32_t loud;    // signals looked at
    uint32_t synced;  // with one of the addresses
    uint32_t good, bad;
    uint32_t twice;  // repeated by the sender, not reported again
    uint32_t acks, sent;
    uint32_t late;    // transmit segments sent late; the packet is corrupted
    uint32_t behind;  // searches dropped because the CPU was too slow
} nrf24_count_t;
