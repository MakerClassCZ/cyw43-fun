// Spectrum: the chip measures the power from one end of the range to the other, chip/sweep.c
#include "screen.h"
#include "sweep.h"  // made from chip/sweep.c

enum { TOP = 16, HIGH = 92, LABELS = 110, FALL = 126, RANGE = 40 * 8 };  // RANGE: 1/8 dB

static const struct {
    uint16_t from, step, n;
} views[] = {{2402, 1, 80}, {2360, 1, 160}, {2300, 4, 140}};

static int mean[STEPS], quiet[STEPS];  // 1/128 dB
static int peak[STEPS], row[STEPS];    // 1/8 dB; row = loudest since the last line of the waterfall
static uint32_t view, gain = 4, number, sweeps, us, rows;

static int set(void) {
    int e = sweep_set(views[view].from, views[view].step, views[view].n, gain, &number);
    sweeps = rows = 0;
    memset(peak, 0, sizeof peak);
    memset(row, 0, sizeof row);
    return e;
}

static int open(void) {
    int result = 0, e = cyw_run(&sweep);
    if (!e)
        e = sweep_start(&result);
    fill(0, FALL, LCD_W, LCD_H - FALL, BLACK);
    return first_error(first_error(e, result), e || result ? 0 : set());
}

static void take(const sweep_t *s) {
    for (int i = 0; i < views[view].n; i++) {
        int m = db8(s->mean[i]), p = db8(s->peak[i]);
        if (!sweeps)
            mean[i] = quiet[i] = m * 16;
        mean[i] += (m * 16 - mean[i]) / 16;
        // down fast, up slowly: follows the moments without a signal
        quiet[i] += m * 16 < quiet[i] ? (m * 16 - quiet[i]) / 16 - 1 : 1;
        if (p > peak[i])
            peak[i] = p;
        else if (!(sweeps & 3) && peak[i] > mean[i] / 16)
            peak[i]--;
        if (p > row[i])
            row[i] = p;
    }
    sweeps++;
    rows++;
    us = s->us;
}

static int poll(void) {
    static sweep_t s;
    int k = sweep_pop_sweeps(&s, 1);
    if (k <= 0 || s.number != number)
        return k < 0 ? k : 0;
    if (!frozen)
        take(&s);
    return 1;
}

static int height(int v) {
    return TOP + HIGH - 1 - clamp(v * (HIGH - 1) / RANGE, 0, HIGH - 1);
}

static int at(int mhz) {  // the middle of its column
    return (2 * (mhz - views[view].from) / views[view].step + 1) * LCD_W / (2 * views[view].n);
}

static void draw(void) {
    char t[64];
    int n = views[view].n;
    fill(0, 0, LCD_W, FALL, BLACK);
    snprintf(t, sizeof t, "%d-%d MHz  gain %lu  %lu/s", views[view].from,
             views[view].from + (n - 1) * views[view].step, gain, us ? (1000000 + us / 2) / us : 0);
    header("Spectrum", frozen ? "HOLD" : t, frozen ? RED : GREY);
    for (int d = 10; d < 40; d += 10)
        for (int x = 0; x < LCD_W; x += 2)
            lcd[height(d * 8)][x] = GRID;
    for (int i = 0; i < n; i++) {
        int x = i * LCD_W / n, w = (i + 1) * LCD_W / n - x, y = height(mean[i] / 16);
        fill(x, y, w > 3 ? w - 1 : w, TOP + HIGH - y, BLUE);
        fill(x, y, w > 3 ? w - 1 : w, 1, SKY);
        fill(x, height(peak[i]), w, 1, YELLOW);
    }
    if (view < 2)  // Wi-Fi channels
        for (int c = 1; c <= 13; c += view ? 5 : 1) {
            int mhz = 2407 + 5 * c, i = mhz - views[view].from, over = (mean[i] - quiet[i]) / 128;
            snprintf(t, sizeof t, view ? "ch %d" : "%d", c);
            text(at(mhz) - (int)strlen(t) * FONT_W / 2, LABELS + 2, t,
                 over > 8   ? RED
                 : over > 3 ? YELLOW
                            : WHITE);
        }
    else
        for (int mhz = 2350; mhz <= 2850; mhz += 100) {
            snprintf(t, sizeof t, "%d", mhz);
            text(clamp(at(mhz) - 12, 0, LCD_W - 24), LABELS + 2, t, WHITE);
        }
    if (!rows || frozen)
        return;
    rows = 0;
    memmove(lcd[FALL + 1], lcd[FALL], (LCD_H - FALL - 1) * LCD_W);
    for (int i = 0; i < n; i++) {
        int x = i * LCD_W / n, w = (i + 1) * LCD_W / n - x;
        fill(x, FALL, w, 1, clamp((row[i] - quiet[i] / 16 - 16) * 127 / (26 * 8), 0, 127));
        row[i] = 0;
    }
}

static void key(int c) {
    if (c == 'u' && gain < 7)
        gain++;
    if (c == 'd' && gain > 0)
        gain--;
    if (c == 'r')
        view = (view + 1) % count_of(views);
    if (c == 'l')
        view = (view + count_of(views) - 1) % count_of(views);
    if (c == 'l' || c == 'r' || c == 'x')
        fill(0, FALL, LCD_W, LCD_H - FALL, BLACK);
    set();
}

static void state(void) {
    printf("%lu sweeps, %lu us each, view %lu, gain %lu;", sweeps, us, view, gain);
    for (int i = 0; i < views[view].n; i++)
        printf(" %d/%d", mean[i] / 128, peak[i] / 8);
    printf("\n");
}

static void icon(int x, int y, int colour) {
    static const uint8_t h[] = {6, 10, 22, 30, 18, 8, 14, 5};
    for (int i = 0; i < 8; i++)
        fill(x + i * 4, y + 32 - h[i], 3, h[i], colour);
}

const screen_t spectrum = {
    .name = "Spectrum",
    .about = "power from 2300 to 2856 MHz, waterfall",
    .keys = "left/right range   up/down gain",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .state = state,
};
