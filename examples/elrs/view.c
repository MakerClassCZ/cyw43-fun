// SPDX-License-Identifier: MIT
#include "view.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *view_state(const status_t *s) {
    return s->state == ELRS_WAIT   ? "searching"
           : s->state == ELRS_HUNT ? "finding the hop order"
           : s->missing > 50       ? "signal lost"
                                   : "receiving";
}

int view_switch(uint32_t value) {
    return 1000 + value * 1000 / 127;
}

static void add(view_t *v, const char *format, ...) {
    memmove(v->changes + 1, v->changes, sizeof v->changes - sizeof v->changes[0]);
    v->changes[0].ms = v->ms;
    va_list a;
    va_start(a, format);
    vsnprintf(v->changes[0].text, VIEW_TEXT, format, a);
    va_end(a);
    v->count++;
}

void view_update(view_t *v, const status_t *s, uint32_t ms) {
    enum { MOVED = 60, REST_MS = 250 };  // of 1024: a stick counts when it moved so far and stopped

    static elrs_sticks_t noted, last;
    static uint32_t since[4], starts;
    const elrs_sticks_t *a = &s->sticks;
    v->ms = ms;
    if (s->starts != starts) {
        memset(&noted, 0, sizeof noted);
        if (s->starts)
            add(v, "transmitter found");
    }
    starts = s->starts;
    if (v->now.state == ELRS_FOLLOW && s->state == ELRS_WAIT)
        add(v, "transmitter gone");
    if (v->now.state != ELRS_FOLLOW && s->state == ELRS_FOLLOW)
        add(v, "hop order found");
    for (int k = 0; k < 12; k++) {
        if (!(a->seen >> k & 1))
            continue;
        int is = a->channel[k], was = noted.channel[k];
        if (!(noted.seen >> k & 1)) {  // the first value is no change
            noted.channel[k] = is;
            noted.seen |= 1 << k;
            if (k < 4)
                since[k] = ms;
        } else if (k == 4 && is != was) {
            add(v, "CH5  %s", is ? "on" : "off");
            noted.channel[k] = is;
        } else if (k > 4 && abs(is - was) > 2) {
            add(v, "CH%-2d %d > %d", k + 1, view_switch(was), view_switch(is));
            noted.channel[k] = is;
        } else if (k < 4) {
            if (abs(is - last.channel[k]) > 8 || s->missing > 10)
                since[k] = ms;
            else if (abs(is - was) > MOVED && ms - since[k] > REST_MS) {
                add(v, "CH%d  %d > %d", k + 1, was, is);
                noted.channel[k] = is;
            }
        }
        if (k < 4 && since[k] == ms)
            last.channel[k] = is;
    }
    v->now = *s;
}

static int swing(uint32_t ms, uint32_t period) {  // 0 to 1023 and back, waits at both ends
    int p = ms % period * 3072 / period;
    return p < 1024 ? p : p < 1536 ? 1023 : p < 2560 ? 2559 - p : 0;
}

void view_demo(status_t *s, uint32_t ms) {
    static uint32_t from;
    if (!from)
        from = ms;
    ms -= from;
    memset(s, 0, sizeof *s);
    s->channel = ms < 1500 ? ELRS_SYNC_CHANNEL : ms / 16 * 37 % ELRS_CHANNELS;
    s->state = ms < 1500 ? ELRS_WAIT : ms < 2000 ? ELRS_HUNT : ELRS_FOLLOW;
    if (ms < 1500)
        return;
    s->starts = 1, s->ratio = 2, s->place = ms / 16 % ELRS_PLACES;
    for (int k = 0; k < 4; k++)
        s->sticks.channel[k] = swing(ms + 700 * k, 5000 + 1300 * k);
    s->sticks.channel[4] = ms / 4000 & 1;
    for (int k = 5; k < 12; k++)
        s->sticks.channel[k] = ms / (3000 + 1100 * k) % 3 * 127 / 2;
    s->sticks.seen = 0xfff;
    s->expected = ms / 4, s->packets = s->expected * 97 / 100, s->syncs = ms / 1280;
    s->percent = 94 + ms / 700 % 7;
    s->dbm = -62 - (int)(ms / 500 % 9);
    s->offset_hz = 21500;
}
