// Types shared by the chip and the Pico
#pragma once
#include <stdint.h>

enum { MICROBIT_MAX = 251 };  // data in a frame; a micro:bit receives 29 with the usual settings

typedef struct {
    uint32_t ms;  // reception time, cyw_time_ms()
    int16_t dbm;  // signal strength, see cyw_radio_dbm()
    uint8_t group;
    uint8_t protocol;  // 1 = datagram: everything from MakeCode and MicroPython
    uint8_t length;
    uint8_t data[MICROBIT_MAX];
} microbit_frame_t;

typedef struct {
    uint32_t sent, good, bad;
    uint32_t late;  // transmit segments sent late; the frame is corrupted
} microbit_count_t;
