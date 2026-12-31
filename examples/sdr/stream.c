// The chip gives 1 MS/s, see modules/stream. Core 1 filters, and keeps every 4th sample, or in the
// wide mode all of them with 2 bits. Core 0 moves the data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/multicore.h"
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"
#include "tusb.h"
#include "cyw/host.h"
#include "stream.h"
#include "cyw_stream.h"  // made from modules/stream

#ifndef SDR_PACKETS
#define SDR_PACKETS 128  // 2 ms each, for when the PC is busy
#endif
enum {
    SAMPLES = CYW_STREAM_SAMPLES,
    IN = 32,
    OUT = SDR_PACKETS,
    TAPS = 32,
    LESS = 4,
    OUT_BYTES = 2 * SDR_SAMPLES
};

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

static cyw_stream_block_t in[IN];
static packet_t out[OUT];
static volatile uint32_t in_w, in_r, out_w, out_r, lost;
static volatile uint32_t retuned;  // sample number when the frequency last changed
static int16_t taps[TAPS / 2];

uint32_t sdr_hz = 2440000000, sdr_gain = 3;
bool sdr_to_pc;
static bool on;
static uint32_t newest;  // sample number of the last block from the chip
static volatile bool wide;
static uint8_t *volatile copy_to;

static void make_tables(void) {
    float sum = 0, h[TAPS / 2];
    for (int i = 0; i < TAPS / 2; i++) {  // low pass at 0.42 of the new rate
        float t = i - (TAPS - 1) / 2.f, x = 6.2831853f * .42f / LESS * t;
        h[i] = sinf(x) / x * (.54f + .46f * cosf(6.2831853f * t / TAPS));
        sum += 2 * h[i];
    }
    for (int i = 0; i < TAPS / 2; i++)
        taps[i] = lroundf(h[i] / sum * 8192);
}

static uint8_t byte(int v) {
    v = (v >> 12) - 127;  // twice the size, and the middle from 127.5 * 2 to 128
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

// 2 bits: sign, and 1 = larger than the level, which 32 % of the values are
static inline uint32_t two_bits(int v, int level, int32_t *above) {
    bool large = (v < 0 ? -v : v) > level;
    *above += large;
    return (v < 0) << 1 | large;
}

static void __not_in_flash_func(filter)(void) {           // core 1
    static uint8_t x[TAPS + SAMPLES], y[TAPS + SAMPLES];  // bytes are the fastest to read
    uint32_t last = 0, number = 0, fill = 0;
    int32_t level = 20 << 16;
    bool was_wide = false;
    while (true) {
        while (in_r == in_w)
            tight_loop_contents();
        const cyw_stream_block_t *b = &in[in_r % IN];
        if (b->sample) {  // else tuned again
            lost += (b->sample - last) / SAMPLES;
            if (b->silent && b->sample - retuned > 8192)  // else only the change of the frequency
                lost++;
        }
        last = b->sample + SAMPLES;
        memcpy(x, x + SAMPLES, TAPS);
        memcpy(y, y + SAMPLES, TAPS);
        const uint8_t *p = b->iq;
        for (int k = 0; k < SAMPLES; k++, p += 2) {
            x[TAPS + k] = p[0];
            y[TAPS + k] = p[1];
        }
        __dmb();
        in_r++;
        bool w = wide;
        if (w != was_wide)
            fill = 0;
        was_wide = w;
        int32_t above = 0;
        for (int g = 0; g < SAMPLES; g += w ? 2 : LESS) {
            packet_t *o = &out[out_w % OUT];
            if (w) {
                uint32_t v = 0;
                for (int k = TAPS + g; k < TAPS + g + 2; k++)
                    v = v << 4 | two_bits(4 * x[k] - 510, level >> 16, &above) << 2 |
                        two_bits(4 * y[k] - 510, level >> 16, &above);
                o->iq[fill++] = v;
            } else {
                const uint8_t *u = x + g + 1, *v = y + g + 1;
                int i = 0, q = 0;
#pragma GCC unroll 16
                for (int k = 0; k < TAPS / 2; k++) {
                    i += (u[k] + u[TAPS - 1 - k]) * taps[k];
                    q += (v[k] + v[TAPS - 1 - k]) * taps[k];
                }
                o->iq[fill++] = byte(i);
                o->iq[fill++] = byte(q);
            }
            if (fill < OUT_BYTES)
                continue;
            fill = 0;
            if (copy_to && !w) {
                memcpy(copy_to, o->iq, OUT_BYTES);
                __dmb();
                copy_to = NULL;
            }
            o->head = (head_t){"CYIQ", OUT_BYTES, 0, number++, lost};
            __dmb();
            if (out_w - out_r < OUT - 1)
                out_w++;
            else
                lost += OUT_BYTES / 2 * LESS / SAMPLES;  // the PC does not take them
        }
        if (w)
            level += above * 100 - SAMPLES * 64;
    }
}

static void say(const char *text) {
    head_t h = {"CYIQ", strlen(text), 1, 0, lost};
    if (!sdr_to_pc)
        return;
    stdio_usb.out_chars((const char *)&h, sizeof h);
    stdio_usb.out_chars(text, h.bytes);
}

static int listen(uint32_t hz, uint32_t gain) {
    static uint32_t start_hz, was_gain;
    int32_t far = hz - start_hz;
    int result = 0, e;
    if (on && hz == sdr_hz && gain == was_gain)
        return CYW_OK;
    if (on && gain == was_gain && abs(far) < 2000000) {  // the stream goes on, 0.06 ms are missing
        e = cyw_stream_tune_at(newest, hz, &result);     // has passed, so at once
        if (!e && !result) {
            retuned = newest;
            sdr_hz = hz;
            return CYW_OK;
        }
        if (e || result == CYW_E_TUNE) {
            on = false;
            return e ? e : result;
        }
    }
    sdr_hz = start_hz = hz;
    sdr_gain = was_gain = gain;
    newest = retuned = 0;
    e = cyw_stream_listen(hz, gain, &result);
    e = e ? e : result;
    on = !e;
    return e;
}

int sdr_tune(uint32_t hz, uint32_t gain) {
    static uint32_t good = 2440000000;
    if (hz < SDR_HZ_MIN || hz > SDR_HZ_MAX)
        return CYW_E_TUNE;
    gain = MIN(gain, 7u);
    int e = listen(hz, gain);
    if (!e)
        good = hz;
    else if (e == CYW_E_TUNE)  // the limits differ per board
        listen(good, gain);
    return e;
}

int sdr_start(void) {
    static bool ready;
    if (!ready) {
        make_tables();
        multicore_launch_core1(filter);
        ready = true;
    }
    on = sdr_to_pc = wide = false;
    int result = 0, e = cyw_run(&cyw_stream);
    if (!e)
        e = cyw_stream_start(&result);
    return e ? e : result;
}

void sdr_copy(uint8_t iq[2 * SDR_SAMPLES]) {
    copy_to = iq;
}

bool sdr_copied(void) {
    return !copy_to;
}

static void command(const char *line) {
    uint32_t v = strtoul(line + 1, NULL, 10), hz = sdr_hz, gain = sdr_gain;
    switch (line[0]) {
    case 'F':
    case 'W':
        wide = line[0] == 'W';
        hz = v;
        break;
    case 'G':
        gain = v;
        break;
    case 'S':
        on = sdr_to_pc = wide = false;
        cyw_stream_stop();
        return;
    case '?': {
        char t[160];
        cyw_stream_health_t h = {0};
        cyw_stream_read_health(&h);
        snprintf(t, sizeof t,
                 "%lu Hz, gain %lu, %s; chip: %lu blocks, %lu times late, %lu lost, at most %lu "
                 "samples behind; %lu blocks lost in all",
                 hz, gain,
                 !on    ? "off"
                 : wide ? "on, 1 MS/s"
                        : "on",
                 h.blocks, h.late, h.lost, h.behind, lost);
        sdr_to_pc = true;
        say(t);
        return;
    }
    default:
        say("F hertz, W hertz, G 0 to 7, S, ?");
        return;
    }
    sdr_to_pc = true;
    int e = sdr_tune(hz, gain);
    if (e)
        say(cyw_strerror(e));
}

bool sdr_running(void) {
    return on;
}

static char waiting[8][32];
static uint32_t waiting_w, waiting_r;

void sdr_line(const char *line) {
    if (waiting_w - waiting_r < 8)
        snprintf(waiting[waiting_w++ % 8], sizeof waiting[0], "%s", line);
}

int sdr_step(void) {
    static uint32_t done;                 // bytes of the packet that goes out
    if (!done && waiting_r != waiting_w)  // answers only between two packets
        command(waiting[waiting_r++ % 8]);
    if (on) {
        uint32_t w = in_w, room = IN - (w - in_r), most = MIN(MIN(room, IN - w % IN), 8);
        int k = most ? cyw_stream_pop_blocks(&in[w % IN], most) : 0;
        __dmb();
        if (k < 0) {
            on = false;
            say(cyw_strerror(k));
            return k;
        }
        if (k)
            newest = in[(w + k - 1) % IN].sample;
        in_w = w + k;
    }
    if (!sdr_to_pc && !done)
        out_r = out_w;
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
    return CYW_OK;
}
