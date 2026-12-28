// Records bursts of 8192 samples at 20 MS/s, or computes spectra of them all the time. The sign of
// Q and the units are those of the ESP-SDR protocol, see browser.c
#include <string.h>
#include "cyw_radio.h"
#include "burst_types.h"
#include "fft.h"

enum { N = CYW_RADIO_RING, FULL = 425 };  // us until the ring has only new samples

CYW_SHARED(uint8_t, data[BURST * 5 / 2]);  // the burst, packed
CYW_QUEUE(frame_t, frames, 2);
CYW_SHARED(volatile uint32_t, want) = 0;  // the Pico wants a frame; until then the power adds up
static uint32_t raw[N], bits_n, hold, gain = 20, ffts, peak, started;
static bool ready;

static int cut(int v, int shift, int most) {
    v = (v + (1 << (shift - 1))) >> shift;
    return v > most ? most : v < -most ? -most : v;
}

static uint32_t larger(uint32_t a, int v) {
    uint32_t b = v < 0 ? -v : v;
    return b > a ? b : a;
}

CYW_CALL(int, start) {
    int e = cyw_radio_start();
    fft_init();
    ready = !e;
    return e;
}

CYW_CALL(int, tune, uint32_t mhz, uint32_t step) {  // gain step as in cyw_radio_gain()
    int e = cyw_radio_tune(mhz);
    cyw_radio_gain(gain = step);
    return e < 0 ? e : CYW_OK;
}

CYW_CALL(void, gain_to, uint32_t step) {
    if (step != gain)
        cyw_radio_gain(gain = step);
}

// Pairs of I and -Q, 8 or 10 bits each, the lowest bit first, go to data[]
CYW_CALL(void, record, uint32_t n, uint32_t bits, burst_t *r) {
    uint32_t t = cyw_time_us(), have = 0;
    uint64_t hold = 0;
    uint8_t *to = data;
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    cyw_wait_us(FULL);
    cyw_radio_capture_stop();
    r->us = cyw_time_us() - t;
    r->peak = 0;
    cyw_radio_samples(cyw_radio_capture_oldest(), n, raw);
    for (uint32_t i = 0; i < n; i++) {
        int a = cyw_radio_i(raw[i]), b = -cyw_radio_q(raw[i]);
        r->peak = larger(larger(r->peak, a), b);
        if (bits == 8) {
            *to++ = cut(a, 5, 127);
            *to++ = cut(b, 5, 127);
            continue;
        }
        hold |= (uint64_t)((cut(a, 3, 511) & 1023) | (cut(b, 3, 511) & 1023) << 10) << have;
        for (have += 20; have >= 8; have -= 8, hold >>= 8)
            *to++ = hold;
    }
    if (have)
        *to = hold;
}

// Spectra with 2^log2 bins, 8 to 11, until it is called with 0. keep: the largest power, not the
// sum
CYW_CALL(void, spectra, uint32_t log2, bool keep) {
    bits_n = log2, hold = keep;
    ffts = peak = want = 0;
    cyw_radio_capture_stop();
    if (!log2)
        return;
    fft_clear();
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    started = cyw_time_us();
}

void cyw_loop(void) {  // while one burst is recorded, the one before goes through the FFT
    static frame_t f;
    int i0, q0;
    if (!ready || !bits_n)
        return;
    while (cyw_time_us() - started < FULL) {
    }
    cyw_radio_capture_stop();
    cyw_radio_samples(cyw_radio_capture_oldest(), N, raw);
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    started = cyw_time_us();
    peak = larger(peak, fft_scan(raw, N, &i0, &q0));
    for (uint32_t i = 0; i < N; i += 1 << bits_n, ffts++)
        fft_add(raw + i, bits_n, hold, i0, q0);
    if (!want)
        return;
    fft_result(f.bins, bits_n, hold ? 1 : ffts);
    f.ffts = ffts, f.peak = peak;
    ffts = peak = want = 0;
    cyw_push(frames, &f);
}
