// Pico W as a receiver for SDR programs: an unbroken stream of 250 000 samples a second over USB,
// 2391 to 2500 MHz. On the PC runs rtl_tcp.py. The chip gives 1 MS/s, see tuner.c. Core 1 turns the
// rest of the frequency away, filters, and keeps every 4th sample. Core 0 moves the data.
//
// Lines from the PC: F hertz, G gain 0 to 7 (3 dB each), S = stop, ? = state. To the PC: packets of
// head_t and samples, 8 bits I, 8 bits Q, or text.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hardware/clocks.h"
#include "pico/multicore.h"
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"
#include "tusb.h"
#include "cyw/host.h"
#include "tuner.h"  // made from tuner.c

enum { IN = 32, OUT = 128, TAPS = 32, LESS = 4, OUT_BYTES = 1024 };

typedef struct {
    char magic[4];
    uint16_t bytes, text;  // text: 1 = an answer, 0 = samples
    uint32_t number;
    uint32_t lost;  // blocks of 256 us so far
} head_t;

typedef struct {
    head_t head;
    uint8_t iq[OUT_BYTES];
} packet_t;

static block_t in[IN];
static packet_t out[OUT];
static volatile uint32_t in_w, in_r, out_w, out_r, lost;
static volatile uint32_t turn;  // of the rest of the frequency in a sample, 2^32 = once
static int16_t taps[TAPS / 2], wave[1024];

static uint32_t hz = 2440000000, gain = 3;
static bool on;

static void make_tables(void) {
    float sum = 0, h[TAPS / 2];
    for (int i = 0; i < TAPS / 2; i++) {  // low pass at 0.42 of the new rate
        float t = i - (TAPS - 1) / 2.f, x = 6.2831853f * .42f / LESS * t;
        h[i] = sinf(x) / x * (.54f + .46f * cosf(6.2831853f * t / TAPS));
        sum += 2 * h[i];
    }
    for (int i = 0; i < TAPS / 2; i++)
        taps[i] = lroundf(h[i] / sum * 8192);
    for (int i = 0; i < 1024; i++)
        wave[i] = lroundf(16383 * cosf(i * 6.2831853f / 1024));
}

static uint8_t byte(int v) {
    v = (v >> 14) + 128;
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void __not_in_flash_func(filter)(void) {  // core 1
    static int16_t x[TAPS + SAMPLES], y[TAPS + SAMPLES];
    uint32_t phase = 0, last = 1000, number = 0, fill = 0;
    while (true) {
        while (in_r == in_w)
            tight_loop_contents();
        const block_t *b = &in[in_r % IN];
        uint32_t missing = b->number - last - 1;
        if (missing < 1u << 31)  // else it goes backwards: tuned again
            lost += missing < 900 ? missing : 1;
        last = b->number;
        memcpy(x, x + SAMPLES, sizeof(int16_t) * TAPS);
        memcpy(y, y + SAMPLES, sizeof(int16_t) * TAPS);
        const uint8_t *p = b->iq;
        for (int k = 0; k < SAMPLES; k++, p += 2, phase += turn) {
            int i = 2 * p[0] - 255, q = 2 * p[1] - 255;
            int c = wave[phase >> 22], s = wave[((phase >> 22) - 256) & 1023];
            x[TAPS + k] = (i * c + q * s + 4096) >> 13;
            y[TAPS + k] = (q * c - i * s + 4096) >> 13;
        }
        __dmb();
        in_r++;
        for (int g = 0; g < SAMPLES; g += LESS) {
            const int16_t *u = x + g + 1, *v = y + g + 1;
            int i = 0, q = 0;
#pragma GCC unroll 16
            for (int k = 0; k < TAPS / 2; k++) {
                i += (u[k] + u[TAPS - 1 - k]) * taps[k];
                q += (v[k] + v[TAPS - 1 - k]) * taps[k];
            }
            packet_t *o = &out[out_w % OUT];
            o->iq[fill++] = byte(i);
            o->iq[fill++] = byte(q);
            if (fill < OUT_BYTES)
                continue;
            fill = 0;
            o->head = (head_t){"CYIQ", OUT_BYTES, 0, number++, lost};
            __dmb();
            if (out_w - out_r < OUT - 1)
                out_w++;
            else
                lost += OUT_BYTES / 2 * LESS / SAMPLES;  // the PC does not take them
        }
    }
}

static void say(const char *text) {
    head_t h = {"CYIQ", strlen(text), 1, 0, lost};
    stdio_usb.out_chars((const char *)&h, sizeof h);
    stdio_usb.out_chars(text, h.bytes);
}

static void tune(void) {
    static uint32_t was_mhz, was_gain = 99;
    uint32_t mhz = (hz + 500000) / 1000000;
    int32_t rest = hz - mhz * 1000000;
    turn = (int64_t)rest * 4294967296LL / 1000000;
    if (on && mhz == was_mhz && gain == was_gain)
        return;
    int result = 0, e = tuner_listen(mhz, gain, &result);
    on = !e && !result;
    if (!on)
        say(cyw_strerror(e ? e : result));
    was_mhz = mhz, was_gain = gain;
}

static void command(const char *line) {
    uint32_t v = strtoul(line + 1, NULL, 10);
    switch (line[0]) {
    case 'F':
        if (v < 2391000000u || v > 2500000000u) {
            say("2391 to 2500 MHz");
            return;
        }
        hz = v;
        break;
    case 'G':
        gain = v > 7 ? 7 : v;
        break;
    case 'S':
        on = false;
        tuner_stop();
        return;
    case '?': {
        char t[160];
        health_t h = {0};
        tuner_read_health(&h);
        snprintf(t, sizeof t,
                 "%lu Hz, gain %lu, %s; chip: %lu blocks, %lu times late, %lu lost, at most %lu "
                 "samples behind; %lu blocks lost in all",
                 hz, gain, on ? "on" : "off", h.blocks, h.late, h.lost, h.behind, lost);
        say(t);
        return;
    }
    default:
        say("F hertz, G 0 to 7, S, ?");
        return;
    }
    tune();
}

int main(void) {
    set_sys_clock_khz(200000, true);
    stdio_init_all();
    stdio_set_translate_crlf(&stdio_usb, false);
    make_tables();
    int result;
    cyw_check(cyw_wifi_set_mhz(160));
    cyw_check(cyw_run(&tuner));
    cyw_check(tuner_start(&result));
    cyw_check(result);
    multicore_launch_core1(filter);
    char line[32];
    uint32_t n = 0, done = 0;
    while (true) {
        int c = done ? -1 : getchar_timeout_us(0);  // answers only between two packets
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            if (n)
                command(line);
            n = 0;
        } else if (c >= 0 && n < sizeof line - 1)
            line[n++] = c;
        if (on) {
            uint32_t w = in_w, room = IN - (w - in_r), most = MIN(MIN(room, IN - w % IN), 8);
            int k = most ? tuner_pop_blocks(&in[w % IN], most) : 0;
            __dmb();
            if (k > 0)
                in_w = w + k;
            else if (k < 0) {
                on = false;
                say(cyw_strerror(k));
            }
        }
        if (out_r != out_w && stdio_usb_connected()) {  // no more than fits, so nobody waits
            uint32_t room = tud_cdc_write_available(), k = MIN(room, sizeof(packet_t) - done);
            if (k)
                stdio_usb.out_chars((const char *)&out[out_r % OUT] + done, k);
            done += k;
            if (done == sizeof(packet_t)) {
                done = 0;
                __dmb();
                out_r++;
            }
        }
    }
}
