// SDR: the receiver of examples/sdr. Its rtl_tcp.py on the PC passes the samples to SDR++ and other
// programs. The display shows the same 250 kHz, also without a PC.
#include "hardware/sync.h"
#include "screen.h"
#include "../sdr/stream.h"

enum { N = 256, TOP = 34, HIGH = 80, FALL = 130, RANGE = 50 * 8 };  // RANGE: 1/8 dB

static const uint32_t steps[] = {10000, 100000, 1000000, 10000000};
static uint32_t step = 2, lines;
static int mean[N];  // 1/8 dB

static int open(void) {
    int e = sdr_start();
    lines = 0;
    fill(0, FALL, LCD_W, LCD_H - FALL, BLACK);
    if (!e)
        e = sdr_tune(sdr_hz, sdr_gain);
    return sdr_running() ? 0 : e;
}

// Power spectrum of 256 samples with a Hann window
static void spectrum256(const uint8_t *iq, uint32_t *power) {
    static int16_t wave[N], window[N];
    static int re[N], im[N];
    if (!window[N / 2])
        for (int i = 0; i < N; i++) {  // a quarter turn later it is the sine
            static const float c1 = 0.99969882f, s1 = 0.02454123f;  // 1/256 of a turn
            static float c = 1, s;
            wave[i] = c * 16383;
            window[i] = (1 - c) * 8191;
            float t = c * c1 - s * s1;
            s = s * c1 + c * s1, c = t;
        }
    for (int i = 0; i < N; i++) {
        int j = 0;
        for (int b = 0; b < 8; b++)
            j |= (i >> b & 1) << (7 - b);
        re[j] = (2 * iq[2 * i] - 255) * window[i] >> 8;
        im[j] = (2 * iq[2 * i + 1] - 255) * window[i] >> 8;
    }
    for (int half = 1; half < N; half *= 2)
        for (int k = 0; k < half; k++) {
            int turn = k * (N / 2 / half), c = wave[turn], s = -wave[(turn + N - N / 4) % N];
            for (int a = k, b = k + half; b < N; a += 2 * half, b += 2 * half) {
                int x = (re[b] * c - im[b] * s) >> 14, y = (re[b] * s + im[b] * c) >> 14;
                re[b] = (re[a] - x) >> 1, im[b] = (im[a] - y) >> 1;
                re[a] = (re[a] + x) >> 1, im[a] = (im[a] + y) >> 1;
            }
        }
    for (int i = 0; i < N; i++) {
        int j = (i + N / 2) % N;
        power[i] += re[j] * re[j] + im[j] * im[j];
    }
}

static uint8_t iq[2 * SDR_SAMPLES];

static int poll(void) {
    static uint32_t t;
    int e = sdr_step();
    if (!e && !sdr_running())  // the PC left
        e = sdr_tune(sdr_hz, sdr_gain);
    if (e && !sdr_running())
        return e;
    if (sdr_copied() && now_ms() - t >= 50) {
        __dmb();
        t = now_ms();
        return 1;
    }
    return 0;
}

static void draw(void) {
    char t[64];
    uint32_t power[N] = {0};
    fill(0, 0, LCD_W, FALL, BLACK);
    header("SDR over USB",
           frozen      ? "HOLD"
           : sdr_to_pc ? "PC connected"
                       : "no PC",
           frozen      ? RED
           : sdr_to_pc ? YELLOW
                       : GREY);
    snprintf(t, sizeof t, "%lu.%03lu MHz  gain %lu", sdr_hz / 1000000, sdr_hz / 1000 % 1000,
             sdr_gain);
    text(4, 17, t, WHITE);
    snprintf(t, sizeof t, "step %lu kHz", steps[step] / 1000);
    text_right(LCD_W - 4, 17, t, GREY);
    for (int d = 10; d < 50; d += 10)
        for (int x = 0; x < LCD_W; x += 2)
            lcd[TOP + HIGH - 1 - d * 8 * (HIGH - 1) / RANGE][x] = GRID;
    for (int x = 32; x < LCD_W; x += 64) {  // 50 kHz
        for (int y = TOP; y < TOP + HIGH; y += 2)
            lcd[y][x] = GRID;
        snprintf(t, sizeof t, "%+d", (x - 160) * 25 / 32);
        text(x - (int)strlen(t) * 3, TOP + HIGH + 2, x == 160 ? "" : t, GREY);
    }
    if (sdr_copied()) {
        spectrum256(iq, power);
        spectrum256(iq + 2 * N, power);
        sdr_copy(iq);
        if (!frozen)
            memmove(lcd[FALL + 1], lcd[FALL], (LCD_H - FALL - 1) * LCD_W);
        for (int i = 0; i < N && !frozen; i++) {
            int v = db8(power[i] * 16);
            mean[i] = lines ? mean[i] + (v - mean[i]) / 4 : v;
            int x = i * LCD_W / N, w = (i + 1) * LCD_W / N - x;
            fill(x, FALL, w, 1, clamp(v * 127 / RANGE, 0, 127));
        }
        lines++;
    }
    for (int i = 0, was = 0; i < N; i++) {
        int x = i * LCD_W / N, w = (i + 1) * LCD_W / N - x;
        int y = TOP + HIGH - 1 - clamp(mean[i] * (HIGH - 1) / RANGE, 0, HIGH - 1);
        fill(x, y, w, TOP + HIGH - y, SELECTED);
        was = i ? was : y;
        fill(x, MIN(y, was), w, MAX(y, was) - MIN(y, was) + 1, SKY);
        was = y;
    }
}

static void key(int c) {
    uint32_t hz = sdr_hz, gain = sdr_gain;
    if (c == 'l')
        hz -= steps[step];
    if (c == 'r')
        hz += steps[step];
    if (c == 'u' && gain < 7)
        gain++;
    if (c == 'd' && gain > 0)
        gain--;
    if (c == 'x')
        step = (step + 1) % count_of(steps);
    if (hz >= SDR_HZ_MIN && hz <= SDR_HZ_MAX)
        sdr_tune(hz, gain);
}

static void state(void) {
    printf("%lu Hz, gain %lu, to PC %d, %lu spectra;", sdr_hz, sdr_gain, sdr_to_pc, lines);
    for (int i = 0; i < N; i += 4)
        printf(" %d", mean[i] / 8);
    printf("\n");
}

static void icon(int x, int y, int colour) {
    static const int8_t s[] = {0, 5, 9, 12, 13, 12, 9, 5};
    for (int i = 0; i < 32; i++)
        fill(x + i, y + 15 - (i & 8 ? -s[i & 7] : s[i & 7]), 1, 3, colour);
}

const screen_t sdr = {
    .name = "SDR++",
    .about = "receiver for SDR++, GNU Radio and others",
    .keys = "left/right tune  up/down gain  X step",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .line = sdr_line,
    .state = state,
    .every = 50,
};
