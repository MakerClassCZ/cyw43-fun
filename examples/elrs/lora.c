// SPDX-License-Identifier: MIT
#include "lora.h"
#include <string.h>

static const int16_t quarter[65] = {
    // 4096 * sin
    0,    101,  201,  301,  401,  501,  601,  700,  799,  897,  995,  1092, 1189,
    1285, 1380, 1474, 1567, 1660, 1751, 1842, 1931, 2019, 2106, 2191, 2276, 2359,
    2440, 2520, 2598, 2675, 2751, 2824, 2896, 2967, 3035, 3102, 3166, 3229, 3290,
    3349, 3406, 3461, 3513, 3564, 3612, 3659, 3703, 3745, 3784, 3822, 3857, 3889,
    3920, 3948, 3973, 3996, 4017, 4036, 4052, 4065, 4076, 4085, 4091, 4095, 4096};

static int sine(uint32_t turn) {  // 65536 = once around; 1024 = 1
    uint32_t k = (turn + 128) >> 8 & 255;
    int v = quarter[k & 64 ? 64 - (k & 63) : k & 63];
    v = (v + 2) >> 2;
    return k & 128 ? -v : v;
}

static iq_t wave(uint32_t turn) {
    return (iq_t){sine(turn + 16384), sine(turn)};
}

static iq_t twiddle[LORA_MAX];     // exp(-2 pi i k / N)
static uint8_t place[LORA_MAX];    // the bin that the transform leaves here
static uint8_t bins[2][LORA_MAX];  // the bin for each value of the bits; [1]: SF7, short symbols

// Removes the chirp and the carrier offset. An inverted packet is received as its mirror image
static void make_tables(lora_t *l, int offset) {
    int sf = l->rate.sf, N = 1 << sf;
    l->table_offset = offset;
    for (int n = 0; n < N; n++) {
        uint32_t chirp = (uint32_t)(n * n) * (32768 >> sf) - n * 32768u;
        uint32_t drift = (uint32_t)(offset * n) * (65536 >> sf) >> 8;
        l->up[n] = wave(0u - chirp - drift);
        l->other[n] = wave(chirp - drift);
    }
}

// Complex multiplication. 10 bits after the point: the samples have 15 bits, a spectrum adds 7
#define TIMES(re, im, a, b, w)                                                                     \
    do {                                                                                           \
        int32_t a_ = (a), b_ = (b), c_ = (w).i, d_ = (w).q;                                        \
        (re) = (a_ * c_ - b_ * d_) >> 10;                                                          \
        (im) = (a_ * d_ + b_ * c_) >> 10;                                                          \
    } while (0)

typedef struct {
    int32_t i, q;
} wide_t;

static void transform(wide_t *x, int N) {  // decimation in frequency, radix 4
    int len = N;
    if (__builtin_ctz(N) & 1) {
        for (int k = 0; k < N / 2; k++) {
            wide_t a = x[k], b = x[k + N / 2];
            x[k] = (wide_t){a.i + b.i, a.q + b.q};
            TIMES(x[k + N / 2].i, x[k + N / 2].q, a.i - b.i, a.q - b.q, twiddle[k]);
        }
        len /= 2;
    }
    for (int by = N / len; len > 4; len /= 4, by *= 4) {
        int m = len / 4;
        for (int k = 0; k < m; k++) {
            iq_t w1 = twiddle[k * by], w2 = twiddle[2 * k * by], w3 = twiddle[3 * k * by];
            for (wide_t *a = x + k; a < x + N; a += len) {
                wide_t A = a[0], B = a[m], C = a[2 * m], D = a[3 * m];
                int32_t si = A.i + C.i, sq = A.q + C.q, di = A.i - C.i, dq = A.q - C.q;
                int32_t ti = B.i + D.i, tq = B.q + D.q, ei = B.i - D.i, eq = B.q - D.q;
                a[0] = (wide_t){si + ti, sq + tq};
                TIMES(a[m].i, a[m].q, di + eq, dq - ei, w1);
                TIMES(a[2 * m].i, a[2 * m].q, si - ti, sq - tq, w2);
                TIMES(a[3 * m].i, a[3 * m].q, di - eq, dq + ei, w3);
            }
        }
    }
}

static inline uint32_t size_of(int32_t a, int32_t b) {  // about the length of a + ib
    a = a < 0 ? -a : a, b = b < 0 ? -b : b;
    return (a > b ? a + (b * 3 >> 3) : b + (a * 3 >> 3)) >> 5;
}

static int make_place(int k, int N) {
    int at = 0, len = N;
    if (__builtin_ctz(N) & 1)
        len /= 2, at = (k & 1) * len, k >>= 1;
    for (; len > 1; k >>= 2)
        len /= 4, at += (k & 3) * len;
    return at;
}

// Spectrum of a window without its chirp: a symbol is one peak. Returns its bin
static int spectrum(lora_t *l, const iq_t *x, const iq_t *chirp, bool mirror) {
    static wide_t y[LORA_MAX];
    int N = 1 << l->rate.sf;
    if (mirror)
        for (int n = 0; n < N; n++)
            TIMES(y[n].i, y[n].q, x[n].i, -x[n].q, chirp[n]);
    else
        for (int n = 0; n < N; n++)
            TIMES(y[n].i, y[n].q, x[n].i, x[n].q, chirp[n]);
    transform(y, N);
    uint32_t sum = 0, top = 0;
    const uint8_t *to = place;
    for (wide_t *a = y; a < y + N; a += 4, to += 4) {  // the last four-point transforms
        int32_t si = a[0].i + a[2].i, sq = a[0].q + a[2].q, di = a[0].i - a[2].i;
        int32_t dq = a[0].q - a[2].q, ti = a[1].i + a[3].i, tq = a[1].q + a[3].q;
        int32_t ei = a[1].i - a[3].i, eq = a[1].q - a[3].q;
        uint32_t v[4] = {size_of(si + ti, sq + tq), size_of(di + eq, dq - ei),
                         size_of(si - ti, sq - tq), size_of(di - eq, dq + ei)};
#pragma GCC unroll 4
        for (int k = 0; k < 4; k++) {
            l->amp[to[k]] = v[k];
            sum += v[k];
            uint32_t both = v[k] << 8 | to[k];
            top = both > top ? both : top;
        }
    }
    l->mean = (sum >> l->rate.sf) + 1;
    return top & 255;
}

static int centered(int v, int size) {  // -size / 2 to size / 2 - 1
    return ((v + size / 2) & (size - 1)) - size / 2;
}

// Position of the peak in 1/256 of a bin, around zero
static int fine(const lora_t *l, int k) {
    int N = 1 << l->rate.sf, a = l->amp[(k - 1) & (N - 1)], b = l->amp[k],
        c = l->amp[(k + 1) & (N - 1)];
    int part = c > a ? 256 * c / (b + c + 1) : -256 * a / (b + a + 1);
    int least = (c > a ? a : c) * 256 / (b + 1);  // a peak in the middle has two equal neighbours
    part = part > 0 ? part - least / 2 : part + least / 2;
    if ((part > 0) != (c > a))
        part = 0;
    return centered(k * LORA_Q + part, N * LORA_Q);
}

static void begin(lora_t *l, lora_state_t state) {
    l->state = state;
    l->windows = l->found = l->sum = l->sums = l->bits = l->quality = l->strength = 0;
    l->near = l->away = false;
    l->run[0] = l->run[1] = 0;
}

void lora_init(lora_t *l, const lora_rate_t *rate) {
    memset(l, 0, sizeof *l);
    l->rate = *rate;
    int N = 1 << rate->sf;
    for (int k = 0; k < N; k++) {
        twiddle[k] = wave(0u - k * (65536 >> rate->sf));
        place[make_place(k, N)] = k;
        int v = (k - 1) & (N - 1), w = (k + 1) & (N - 1);
        bins[0][v ^ v >> 1] = k;
        bins[1][(w / 4 ^ w / 8) | (w % 4) << 5] = k;
    }
    lora_search(l);
}

void lora_search(lora_t *l) {
    begin(l, LORA_SEARCH);
    l->known = false;
    make_tables(l, 0);
}

void lora_expect(lora_t *l, int offset, bool inverted, bool late) {
    begin(l, LORA_FIRST);
    l->known = true;
    l->late = late;
    l->inverted = inverted;
    if (l->table_offset != offset)
        make_tables(l, offset);
}

static int search(lora_t *l,
                  const iq_t *x) {  // one inversion in even windows, the other in odd ones
    int N = 1 << l->rate.sf, way = l->windows & 1, k = spectrum(l, x, l->up, way);
    if (l->amp[k] * 10u < l->mean * 26) {
        l->run[way] = 0;
        return N * LORA_Q;
    }
    int far = centered(k - l->bin[way], N);
    // Half a chip off, there are two equal peaks two bins apart
    l->run[way] = l->run[way] && far >= -2 && far <= 2 ? l->run[way] + 1 : 1;
    l->bin[way] = k;
    if (l->run[way] < 3)
        return N * LORA_Q;
    int at = fine(l, k);
    begin(l, LORA_ALIGN);
    l->inverted = way;
    return N * LORA_Q - at;
}

// The first four windows of an expected packet, added up: finds it with less signal than a search
static int first(lora_t *l, const iq_t *x) {
    int N = 1 << l->rate.sf, best = 0;
    spectrum(l, x, l->up, l->inverted);
    for (int k = 0; k < N; k++) {
        l->total[k] = (l->windows ? l->total[k] : 0) + l->amp[k] * 256u / l->mean;
        if (l->total[k] > l->total[best])
            best = k;
    }
    if (l->windows < 3)
        return N * LORA_Q;
    for (int k = 0; k < N; k++)
        l->amp[k] = l->total[k] >> 2;
    l->state = LORA_ALIGN;
    return N * LORA_Q - fine(l, best);
}

static int align(lora_t *l, const iq_t *x) {
    enum { NEAR = 3 * LORA_Q };

    int size = LORA_Q << l->rate.sf, k = spectrum(l, x, l->up, l->inverted), at = fine(l, k);
    bool skip = l->known && !l->late;
    bool clear = l->amp[k] * 10u >= l->mean * 24;
    if (clear && at > -NEAR && at < NEAR)
        l->sum += at, l->sums++;
    else if (!skip && clear && at > 8 * LORA_Q - NEAR && at < 8 * LORA_Q + NEAR && !l->found) {
        l->found = 1;
        return size;
    }
    if (skip) {  // three windows are enough. To save time it skips the rest and the sync word
        if (l->windows < 6)
            return size;
        int rest = l->rate.preamble + 2 - l->windows;
        l->state = LORA_DOWN;
        l->windows = -1;
        return size * rest;
    }
    if (l->found || (clear && at > 16 * LORA_Q - NEAR && at < 16 * LORA_Q + NEAR)) {
        l->state = LORA_DOWN;
        l->windows = -1;
    } else if (l->windows > l->rate.preamble + 2) {
        l->state = l->known ? LORA_DOWN : LORA_LOST;  // an expected one ends with LORA_DONE
        l->windows = -1;
    } else if (!l->near && l->sums == 2) {  // the rest is more exact with aligned windows
        int step = size - l->sum / 2;
        l->sum = l->sums = 0;
        l->near = true;
        return step;
    }
    return size;
}

static int down(lora_t *l, const iq_t *x) {
    int size = LORA_Q << l->rate.sf, k = spectrum(l, x, l->other, l->inverted);
    l->down[l->windows] = fine(l, k);
    if (l->windows == 0)
        return size;
    int d = (l->down[0] + centered(l->down[1] - l->down[0], size) / 2);
    int u = l->sums ? l->sum / l->sums : 0;
    if (!l->known && l->amp[k] * 10u < l->mean * 24) {
        l->state = LORA_LOST;
        return size;
    }
    // The window is late by e and the carrier high by f: up = e + f, down = f - e
    int f = centered(u + d, 2 * size) / 2, e = u - f;
    if (l->known && (f > 384 || f < -384))  // rather believe the packets before
        f = 0, e = u, l->away = true;
    l->offset = l->table_offset + f;
    make_tables(l, l->offset);
    l->state = l->rate.extra ? LORA_EXTRA : LORA_PAYLOAD;
    l->windows = -1;
    l->sum = l->sums = 0;
    return size + size / 4 - e;
}

static int extra(lora_t *l, const iq_t *x) {
    int size = LORA_Q << l->rate.sf, k = spectrum(l, x, l->up, l->inverted),
        at = fine(l, k) - LORA_Q;
    if (at > -LORA_Q && at < LORA_Q)
        l->sum += at, l->sums++;
    if (l->windows + 1 < l->rate.extra)
        return size;
    l->state = LORA_PAYLOAD;
    l->windows = -1;
    return size - (l->sums ? l->sum / l->sums : 0);
}

static const uint8_t white[8] = {0xff, 0xfe, 0xfc, 0xf8, 0xf0, 0xe1, 0xc2, 0x85};

static uint32_t codeword(uint32_t d) {  // 4 data bits, then the parity of three of them each
    uint32_t a = d & 1, b = d >> 1 & 1, c = d >> 2 & 1, e = d >> 3;
    return d | (a ^ b ^ c) << 4 | (b ^ c ^ e) << 5 | (a ^ b ^ e) << 6 | (a ^ c ^ e) << 7;
}

static void decode(lora_t *l) {
    l->margin = 1 << 30;
    memcpy(l->packet, white, 8);
    for (int w = 0; w < 16; w++) {
        int best = -(1 << 30), second = best, which = 0;
        for (int d = 0; d < 16; d++) {
            int score = 0;
            uint32_t c = codeword(d);
            for (int j = 0; j < l->rate.check_bits + 4; j++)
                score += c >> j & 1 ? l->soft[w + 16 * j] : -l->soft[w + 16 * j];
            if (score > best)
                second = best, best = score, which = d;
            else if (score > second)
                second = score;
        }
        l->packet[w / 2] ^= which << 4 * (w & 1);
        if (best - second < l->margin)
            l->margin = best - second;
    }
}

static int payload(lora_t *l, const iq_t *x) {
    int sf = l->rate.sf, N = 1 << sf, k = spectrum(l, x, l->up, l->inverted);
    bool few = sf == 7 && l->windows < 8;  // 5 bits instead of 7
    uint16_t v[LORA_MAX];
    uint32_t scale = (64 << 12) / l->mean;
    for (int n = 0; n < N; n++)
        v[n] = l->amp[bins[few][n]];
    for (int b = 0, n = N; b < (few ? 5 : sf); b++) {
        // Strongest bin with a one against that with a zero. Then the bit does not matter any more
        int zero = 0, one = 0;
        n /= 2;
        for (int j = 0; j < n; j++) {
            int c = v[2 * j], d = v[2 * j + 1];
            zero = c > zero ? c : zero, one = d > one ? d : one;
            v[j] = c > d ? c : d;
        }
        l->soft[l->bits++] = (int32_t)((one - zero) * scale) >> 12;
    }
    l->quality += l->amp[k] * 16 / l->mean;
    l->strength += l->amp[k];
    if (l->windows + 1 == l->rate.payload) {
        l->quality /= l->rate.payload;
        l->strength /= l->rate.payload;
        decode(l);
        l->state = LORA_DONE;
    }
    return N * LORA_Q;
}

int lora_window(lora_t *l, const iq_t *x) {
    static int (*const step[])(lora_t *, const iq_t *) = {search, first, align,
                                                          down,   extra, payload};
    if (l->state > LORA_PAYLOAD)
        lora_search(l);
    int next = step[l->state](l, x);
    l->windows++;
    return next;
}
