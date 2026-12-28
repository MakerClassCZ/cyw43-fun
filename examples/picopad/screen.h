// One screen of the application: a program for the chip and what the display shows of its results
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cyw/host.h"
#include "pico/stdlib.h"
#include "lcd.h"

typedef struct {
    const char *name;
    const char *about, *keys;                // for the menu
    void (*icon)(int x, int y, int colour);  // 32 x 32
    int (*open)(void);                       // loads the program and starts it
    int (*poll)(void);  // fetches results. > 0: there is something new, < 0: an error
    void (*draw)(void);
    void (*key)(int c);              // u d l r = arrows, x = clear
    void (*line)(const char *line);  // from USB, NULL = none
    void (*state)(void);             // one line to USB, for tests
    uint32_t every;                  // ms between two drawings, at least
} screen_t;

extern const screen_t spectrum, networks, bluetooth, mesh, sdr, browser;
extern bool frozen;  // new results are not shown

int first_error(int a, int b);  // of a library function and of the chip program it called
int db8(uint32_t power);        // 80 * log10(power / 16), at least 0

static inline uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static inline int clamp(int v, int low, int high) {
    return v < low ? low : v > high ? high : v;
}
