// SPDX-License-Identifier: MIT
// ExpressLRS 2.4 GHz receiver for a Pico W: shows the sticks of a transmitter on USB, and on the
// display of a PicoPad. The Wi-Fi chip does all the receiving, see radio.c.
//
// Lines from USB: gain 0 to 7, demo (made-up data on and off), quiet (no output), log (a line for
// each packet slot), packets (with the contents, which include the binding ID), state, shot (the
// display as text)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "radio.h"  // made from radio.c
#include "view.h"
#ifdef ELRS_SCREEN
#include "lcd.h"
#endif

static view_t view = {.gain = 3};

static enum { NORMAL, QUIET, LOG, PACKETS } output;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static int checked(int n) {  // number of items, or an error
    cyw_check(n < 0 ? n : CYW_OK);
    return n;
}

static void start(void) {
    int e;
    cyw_check(cyw_run(&radio));
    cyw_check(radio_start_receiver(view.gain, &e));
    cyw_check(e);
}

static void print_status(void) {
    const status_t *s = &view.now;
    printf("%s%s, channel %lu", view.demo ? "made-up data: " : "", view_state(s), s->channel);
    if (s->state != ELRS_WAIT) {
        printf(", %ld%%, %ld dBm |", s->percent, s->dbm);
        for (int k = 0; k < 12; k++) {
            if (!(s->sticks.seen >> k & 1))
                printf(" -");
            else
                printf(" %d", k < 5 ? s->sticks.channel[k] : view_switch(s->sticks.channel[k]));
        }
    }
    printf("\n");
}

static void print_state(void) {
    const status_t *s = &view.now;
    printf("STATE %s, gain %d, channel %lu, packets %lu of %lu, %ld%%, %ld dBm, carrier %ld Hz, "
           "missing %lu, syncs %lu, starts %lu, others %lu, windows %lu, late %lu, behind %ld\n",
           view_state(s), view.gain, s->channel, s->packets, s->expected, s->percent, s->dbm,
           s->offset_hz, s->missing, s->syncs, s->starts, s->others, s->windows, s->late,
           s->behind);
}

static void print_slot(const slot_t *s) {
    printf("SLOT %lu %u %u %u %u %d %d", s->ms, s->channel, s->place, s->n, s->good, s->dbm,
           s->quality);
    for (int i = 0; output == PACKETS && i < 8; i++)
        printf("%s%02x", i ? "" : " ", s->packet[i]);
    printf("\n");
}

static void set_demo(bool on) {
    memset(view.changes, 0, sizeof view.changes);
    memset(&view.now, 0, sizeof view.now);
    view.count = 0;
    view.demo = on;
}

static void set_gain(int gain) {
    if (gain < 0 || gain > 7 || gain == view.gain)
        return;
    view.gain = gain;
    start();
}

static void command(const char *s) {
    if (!strncmp(s, "gain ", 5))
        set_gain(atoi(s + 5));
    else if (!strcmp(s, "demo"))
        set_demo(!view.demo);
    else if (!strcmp(s, "quiet"))
        output = output == QUIET ? NORMAL : QUIET;
    else if (!strcmp(s, "log"))
        output = output == LOG ? NORMAL : LOG;
    else if (!strcmp(s, "packets"))
        output = output == PACKETS ? NORMAL : PACKETS;
    else if (!strcmp(s, "state"))
        print_state();
#ifdef ELRS_SCREEN
    else if (!strcmp(s, "shot")) {
        while (lcd_busy())
            lcd_step();
        lcd_dump();
    }
#endif
    else
        printf("gain 0 to 7, demo, quiet, log, packets, state, shot\n");
}

static void read_usb(void) {
    static char line[32];
    static uint32_t n;
    for (int c; (c = getchar_timeout_us(0)) >= 0;) {
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            if (n)
                command(line);
            n = 0;
        } else if (n < sizeof line - 1)
            line[n++] = c;
    }
}

#ifdef ELRS_SCREEN
static void read_buttons(void) {  // up and down: gain, Y: made-up data
    static const uint8_t pins[] = {4, 5, 8};
    static uint32_t was, since;
    static bool ready;
    if (!ready)
        for (int i = 0; i < 3; i++) {
            gpio_init(pins[i]);
            gpio_pull_up(pins[i]);
        }
    if (!ready || now_ms() - since < 30) {  // they bounce
        ready = true;
        return;
    }
    uint32_t down = 0;
    for (int i = 0; i < 3; i++)
        down |= !gpio_get(pins[i]) << i;
    uint32_t pressed = down & ~was;
    if (down != was)
        since = now_ms();
    was = down;
    if (pressed & 3)
        set_gain(view.gain + (pressed & 1 ? 1 : -1));
    if (pressed & 4)
        set_demo(!view.demo);
}
#endif

int main(void) {
    set_sys_clock_khz(200000, true);
    stdio_init_all();
#ifdef ELRS_SCREEN
    screen_init();
#endif
    cyw_check(cyw_wifi_set_mhz(160));
    start();
    uint32_t printed = 0, shown = 0, last_demo = 0;
    while (true) {
        static slot_t slots[16];
        status_t s;
        int n = checked(radio_pop_slots(slots, 16));
        for (int i = 0; i < n && output >= LOG; i++)
            print_slot(&slots[i]);
        uint32_t ms = now_ms(), count = view.count;
        if (checked(radio_pop_status(&s, 1)) && !view.demo)
            view_update(&view, &s, ms);
        if (view.demo && ms - last_demo >= 20) {
            last_demo = ms;
            view_demo(&s, ms);
            view_update(&view, &s, ms);
        }
        if (view.count != count && output == NORMAL)
            printf("* %s\n", view.changes[0].text);
        if (output == NORMAL && ms - printed >= (view.now.state == ELRS_WAIT ? 2000 : 250)) {
            printed = ms;
            print_status();
        }
        cyw_print_log();
        read_usb();
#ifdef ELRS_SCREEN
        read_buttons();
        if (ms - shown >= 50 && !lcd_busy()) {
            shown = ms;
            screen_draw(&view, ms);
        }
        lcd_step();
        if (!lcd_busy())
            lcd_light(true);
#else
        (void)shown;
#endif
    }
}
