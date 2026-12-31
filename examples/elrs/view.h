// SPDX-License-Identifier: MIT
// What the receiver found, for the console and the display
#pragma once
#include <stdbool.h>
#include "types.h"

enum { VIEW_CHANGES = 6, VIEW_TEXT = 40 };

typedef struct {
    uint32_t ms;
    char text[VIEW_TEXT];
} change_t;

typedef struct {
    status_t now;
    uint32_t ms;  // of `now`
    bool demo;    // made-up data
    int gain;
    change_t changes[VIEW_CHANGES];  // the newest first
    uint32_t count;                  // of all changes
} view_t;

const char *view_state(const status_t *s);
// Position of a switch of channel 6 to 12: 0 to 127 -> 1000 to 2000, as shown in the transmitter
int view_switch(uint32_t value);
void view_update(view_t *v, const status_t *s, uint32_t ms);  // also finds the changes
void view_demo(status_t *s, uint32_t ms);                     // moving sticks without a receiver
#ifdef ELRS_SCREEN
void screen_init(void);
void screen_draw(const view_t *v, uint32_t ms);
#endif
