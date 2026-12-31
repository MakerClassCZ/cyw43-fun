// SPDX-License-Identifier: MIT
// Display of the PicoPad: sticks, switches, link quality and the last changes
#include <stdio.h>
#include <string.h>
#include "lcd.h"
#include "view.h"

void screen_init(void) {
    lcd_init();
}

static void large(int x, int y, const char *s, int colour) {  // twice the size
    for (; *s; s++, x += 2 * FONT_W) {
        const unsigned char *shape = font[*s >= 32 && *s < 127 ? *s - 32 : '?' - 32];
        for (int j = 0; j < FONT_H; j++)
            for (int i = 0; i < FONT_W; i++)
                if (shape[j] >> i & 1)
                    fill(x + 2 * i, y + 2 * j, 2, 2, colour);
    }
}

static void stick(int x, const char *name, int across, int up, bool known, int colour) {
    enum { SIZE = 92, TOP = 32 };

    char t[24];
    fill(x, TOP, SIZE, SIZE, GRID);
    fill(x + 1, TOP + 1, SIZE - 2, SIZE - 2, BLACK);
    fill(x + SIZE / 2, TOP + 1, 1, SIZE - 2, GRID);
    fill(x + 1, TOP + SIZE / 2, SIZE - 2, 1, GRID);
    text(x, 18, name, GREY);
    if (!known)
        return;
    int px = x + 5 + across * (SIZE - 11) / 1023, py = TOP + 5 + (1023 - up) * (SIZE - 11) / 1023;
    fill(px - 4, py - 4, 9, 9, colour);
    snprintf(t, sizeof t, "%4d %4d", across, up);
    text_right(x + SIZE, 18, t, colour);
}

static void switches(const elrs_sticks_t *s, int colour) {
    char t[8];
    for (int k = 4; k < 12; k++) {
        int x = 6 + (k - 4) * 39;
        bool known = s->seen >> k & 1;
        snprintf(t, sizeof t, "CH%d", k + 1);
        text(x + 5, 130, t, GREY);
        fill(x, 143, 35, 14, GRID);
        if (!known)
            continue;
        if (k == 4) {
            fill(x, 143, 35, 14, s->channel[4] ? colour : GRID);
            text(x + 9, 144, s->channel[4] ? "ON" : "OFF", s->channel[4] ? BLACK : WHITE);
        } else {
            fill(x, 143, s->channel[k] * 35 / 127, 14, BLUE);
            snprintf(t, sizeof t, "%d", view_switch(s->channel[k]));
            text(x + 6, 144, t, WHITE);
        }
    }
}

void screen_draw(const view_t *v, uint32_t ms) {
    const status_t *s = &v->now;
    bool fresh = s->state != ELRS_WAIT && s->missing <= 50;
    int colour = fresh ? SKY : GREY;
    char t[48];
    if (lcd_busy())
        return;
    memset(lcd, BLACK, LCD_W * LCD_H);
    header(v->demo ? "ExpressLRS - made-up data" : "ExpressLRS", view_state(s),
           fresh ? SKY : YELLOW);
    const elrs_sticks_t *a = &s->sticks;
    bool known = a->seen & 15;
    stick(6, "4 3", a->channel[3], a->channel[2], known, colour);
    stick(222, "1 2", a->channel[0], a->channel[1], known, colour);
    switches(a, colour);

    if (s->state != ELRS_WAIT) {
        int percent = s->percent, c = percent >= 80 ? SKY : percent >= 50 ? YELLOW : RED;
        snprintf(t, sizeof t, "%d%%", percent);
        large(160 - (int)strlen(t) * FONT_W, 34, t, c == SKY ? WHITE : c);
        bar(110, 62, 100, percent, 100, c);
        snprintf(t, sizeof t, "%d dBm", (int)s->dbm);
        text(110, 74, t, GREY);
        snprintf(t, sizeof t, "carrier %+d kHz", (int)s->offset_hz / 1000);
        text(110, 87, t, GREY);
        snprintf(t, sizeof t, s->ratio ? "telemetry 1:%d" : "no telemetry", 256 >> s->ratio);
        text(110, 100, t, GREY);
    }
    snprintf(t, sizeof t, "channel %d", (int)s->channel);
    text(110, 113, t, GREY);

    fill(6, 162, LCD_W - 12, 1, GRID);
    if (!v->count)
        text(6, 167, "Switch the transmitter on. Rate 250 Hz.", GREY);
    for (int k = 0; k < VIEW_CHANGES && k < (int)v->count; k++) {
        uint32_t ago = (ms - v->changes[k].ms) / 100;
        snprintf(t, sizeof t, "%4d.%d s", (int)ago / 10, (int)ago % 10);
        text(6, 166 + 12 * k, t, GREY);
        text(66, 166 + 12 * k, v->changes[k].text, k ? GREY : WHITE);
    }
    lcd_show();
}
