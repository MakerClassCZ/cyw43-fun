// Receives two channels of IEEE 802.15.4 at once, 10 MHz apart, in the Wi-Fi CPU of the CYW43439
// at 160 MHz. The radio is tuned to the middle between them. The PSM (split.py) takes the samples
// apart into both channels, at two values for each chip, and writes the signs of these values too.
// This CPU reads them, a symbol of one channel, then one of the other.
//
// Times are counted in half chips, 0.25 us. A chip is told by the turn from the one before it: bit
// k of such a word = forwards from chip k - 1 to chip k. Its phase, 0 or 1, says which of the two
// values of a chip lies closer to the peak.
#include <string.h>
#include "cyw_radio.h"
#include "cyw_psm.h"
#include "heard.h"
#include "split.psm.h"

enum {
    SYMBOL = 64,     // half chips, 32 chips, 16 us
    HISTORY = 2048,  // half chips that the PSM keeps
    GAIN = 23,       // fixed: the noise is well above one step of the samples

    // The memory of the samples, as in split.py
    RING = 3840,
    SIGNS = 3840,
    VALUES = 4096,

    // Limits that were found by trying: against an ESP32-C5 and an ESP32-C6
    ALIKE = 9,  // wrong turns of 32 between two symbols of the preamble
    NEAR = 16,  // the same of 64 between them and symbol 0
    SURE = 6,   // wrong turns of 31 that need no second look
    LEAK = 64,  // a frame so many times weaker than one at the same time beside it is its shadow
};

CYW_QUEUE(heard_t, frames, 64);
CYW_SHARED(count_t, n[2]);

typedef struct {
    enum { IDLE, ZEROS, SFD, LENGTH_LOW, LENGTH_HIGH, BYTES } state;

    uint32_t at;       // the next symbol starts here; IDLE: the last look was here
    uint32_t symbols;  // so far
    uint32_t halves;   // of bytes
    uint32_t crc;
    int level;  // what fit() gave at the start
    heard_t h;
} channel_t;

static channel_t channels[2];
static uint32_t signs[8];  // the turns of symbols 0 to 7; in 8 to 15 each one is the other way
static uint16_t crc_table[256];
static bool runs;

// ---- what the PSM has written ------------------------------------------------------------------

static uint32_t blocks, halves, us;  // its last report, the same in half chips, and in us

static uint32_t newest(void) {
    uint32_t r = cyw_psm_report(), more = (r - blocks) & 0xffff;
    blocks = r;
    halves += 32 * more;
    us += 8 * more;
    return halves;
}

static inline uint32_t word(uint32_t at) {
    REG32(MAC_SAMPLE_ADDR) = at * 4;
    __asm__ volatile("nop;nop;nop;nop;nop;nop");
    return REG32(MAC_SAMPLE_DATA);
}

static inline uint32_t place(uint32_t c, uint32_t at) {
    return VALUES + 2048 * c + 1024 * (at & 1) + (at >> 1 & 1023);
}

static inline int re(uint32_t w) {
    return (int16_t)w;
}

static inline int im(uint32_t w) {
    return (int32_t)w >> 16;
}

static uint32_t ones(uint32_t v) {
    v -= v >> 1 & 0x55555555;
    v = (v & 0x33333333) + (v >> 2 & 0x33333333);
    return ((v + (v >> 4)) & 0x0f0f0f0f) * 0x01010101u >> 24;
}

static uint32_t reversed(uint32_t v) {  // __builtin_arm_rbit() begins with GCC 14
    __asm("rbit %0, %1" : "=r"(v) : "r"(v));
    return v;
}

// The turns of the 32 chips that end with chip `last` of a phase, from the signs alone. A chip lies
// on I or on Q, and the next one on the other. So of two ways to pick a sign one always takes the
// larger part, whatever the phase of the carrier is: v[0] or v[1] is right
__attribute__((noinline)) static void quick(uint32_t c, uint32_t phase, uint32_t last,
                                            uint32_t v[2]) {
    uint32_t w[3], first = (last >> 4) - 2, s = 15 - (last & 15);
    for (int k = 0; k < 3; k++)
        w[k] = word(SIGNS + 4 * ((first + k) & 63) + 2 * c + phase);
    uint64_t i = ((uint64_t)(w[0] & 0xffff) << 32 | w[1] << 16 | (w[2] & 0xffff)) >> s;
    uint64_t q = ((uint64_t)(w[0] >> 16) << 32 | (w[1] & 0xffff0000) | w[2] >> 16) >> s;
    uint32_t x = reversed((uint32_t)(i >> 1) ^ (uint32_t)q);
    uint32_t y = reversed(~((uint32_t)i ^ (uint32_t)(q >> 1)));
    v[0] = (x & 0xaaaaaaaa) | (y & 0x55555555);
    v[1] = (y & 0xaaaaaaaa) | (x & 0x55555555);
}

// The turns of the 32 chips from `at` on, from the values. Four times slower
__attribute__((noinline)) static uint32_t exact(uint32_t c, uint32_t at) {
    uint32_t w[33], p = place(c, at - 2), left = 1024 - (p & 1023), v = 0;
    volatile uint32_t *data = &REG32(MAC_SAMPLE_DATA);  // each read goes on to the next word
    w[0] = word(p);
    for (uint32_t k = 1; k < 33; k++)
        w[k] = k == left ? word(p & ~1023u) : *data;
    for (uint32_t k = 0; k < 32; k++) {
        uint32_t a = w[k], b = w[k + 1];
        v |= (uint32_t)(im(b) * re(a) - re(b) * im(a)) >> 31 << k;
    }
    return v;
}

// How well chips 1 to 12 turn as they should: best when `at` is at the peaks
static int fit(uint32_t c, uint32_t at, uint32_t want) {
    uint32_t a = word(place(c, at));
    int sum = 0;
    for (int k = 1; k <= 12; k++) {
        uint32_t b = word(place(c, at += 2));
        int x = (im(b) >> 2) * (re(a) >> 2) - (re(b) >> 2) * (im(a) >> 2);
        sum += (want >> k & 1 ? -x : x) >> 4;
        a = b;
    }
    return sum;
}

static uint32_t power(uint32_t c, uint32_t at) {  // of the 16 chips before
    uint64_t sum = 0;
    for (int k = 0; k < 16; k++) {
        uint32_t w = word(place(c, at -= 2));
        sum += (uint32_t)(re(w) * re(w) + im(w) * im(w));
    }
    return sum / 16;
}

// ---- receiver ----------------------------------------------------------------------------------

static void end(channel_t *r) {
    r->state = IDLE;
    r->at = halves;
}

static void look(uint32_t c) {  // is there a preamble?
    channel_t *r = &channels[c], *other = &channels[!c];
    r->at = halves;
    uint32_t last = halves / 2 - 1, best = 65, from = 0;
    for (uint32_t phase = 0; phase < 2 && best > 4; phase++) {
        uint32_t a[2], b[2];
        quick(c, phase, last, a);
        quick(c, phase, last - 32, b);
        uint32_t e0 = ones(a[0] ^ b[0]), e1 = ones(a[1] ^ b[1]), way = e1 < e0;
        if ((way ? e1 : e0) > ALIKE)  // not the same symbol twice
            continue;
        uint32_t t = signs[0];  // as it looks when its chip 32 - k comes first
        for (uint32_t k = 0; k < 32; k++, t = t >> 1 | t << 31) {
            uint32_t e = ones(a[way] ^ t) + ones(b[way] ^ t);
            if (e < best)
                best = e, from = 2 * (last - 31 + ((32 - k) & 31)) + phase;
        }
    }
    if (best > NEAR)
        return;
    uint32_t was = from - SYMBOL;  // a symbol that is there completely
    int here = fit(c, was, signs[0]), after = fit(c, was + 1, signs[0]);
    int before = fit(c, was - 1, signs[0]);
    if (after > here && after > before)
        here = after, from++;
    else if (before > here)
        here = before, from--;
    // A strong frame can be seen in the other channel too, with its symbols at the same time
    if (other->state != IDLE && ((from - other->at + 3) & (SYMBOL - 1)) < 7) {
        if (here < other->level / LEAK)
            return;
        if (other->level < here / LEAK)
            other->state = IDLE;
    }
    r->state = ZEROS, r->at = from, r->symbols = 0, r->level = here;
}

static uint32_t nearest(uint32_t v, uint32_t *errors) {  // the symbol with these turns
    uint32_t s = 0;
    for (uint32_t k = 0; k < 8; k++) {
        uint32_t e = ones((v ^ signs[k]) & ~1u);  // chip 0 depends on the symbol before
        if (e < *errors)
            *errors = e, s = k;
        if (31 - e < *errors)
            *errors = 31 - e, s = k + 8;
    }
    return s;
}

static void take(uint32_t c, uint32_t s) {  // the next symbol of a frame
    channel_t *r = &channels[c];
    uint8_t *f = r->h.data;
    switch (r->state) {
    case ZEROS:
        if (s == 7)
            r->state = SFD;
        else if (s || r->symbols > 9)
            end(r);
        break;
    case SFD:
        r->state = LENGTH_LOW;
        if (s != 10)
            end(r);
        break;
    case LENGTH_LOW:
        f[0] = s;
        r->state = LENGTH_HIGH;
        break;
    case LENGTH_HIGH:
        f[0] = (f[0] | s << 4) & 127;
        r->state = BYTES, r->halves = 0, r->crc = 0;
        if (f[0] < 5)
            end(r);
        break;
    case BYTES: {
        uint32_t k = r->halves++, b = k / 2 + 1;
        if (!(k & 1)) {
            f[b] = s;
            break;
        }
        f[b] |= s << 4;
        r->crc = r->crc >> 8 ^ crc_table[(r->crc ^ f[b]) & 255];
        if (b < f[0])
            break;
        if (r->crc) {
            n[c].bad++;
        } else {
            n[c].good++;
            r->h.us = us - (halves - r->at) / 4;
            r->h.level = power(c, r->at);
            r->h.upper = c;
            cyw_push(frames, &r->h);
        }
        end(r);
        break;
    }
    default:
        break;
    }
}

static void symbol(uint32_t c) {
    channel_t *r = &channels[c];
    if (halves - r->at > HISTORY - 40) {  // written over soon
        n[c].late++;
        end(r);
        return;
    }
    uint32_t v[2], errors = 99, second = 99;
    quick(c, r->at & 1, r->at / 2 + 31, v);
    uint32_t s = nearest(v[0], &errors), s1 = nearest(v[1], &second);
    if (second < errors)
        errors = second, s = s1;
    if (errors > SURE)
        errors = 99, s = nearest(exact(c, r->at), &errors);
    if (++r->symbols % 16 == 8) {  // the clocks of both sides differ: follow the peaks
        uint32_t want = s < 8 ? signs[s] : ~signs[s - 8];
        int here = fit(c, r->at, want), after = fit(c, r->at + 1, want);
        int before = fit(c, r->at - 1, want);
        here += here / 8;
        if (after > here && after > before)
            r->at++;
        else if (before > here)
            r->at--;
    }
    r->at += SYMBOL;
    take(c, s);
}

void cyw_loop(void) {
    if (!runs)
        return;
    for (int i = 0; i < 40; i++)
        for (uint32_t c = 0; c < 2; c++) {
            channel_t *r = &channels[c];
            int32_t there = newest() - r->at;
            if (r->state != IDLE && there >= SYMBOL)
                symbol(c);
            else if (r->state == IDLE && there >= 2 * SYMBOL)
                look(c);
        }
}

// After cyw_wifi_set_mhz(160) and cyw_run(). lower: 11 to 24, the other channel is lower + 2.
// Again for other channels
CYW_CALL(int, start, uint32_t lower) {
    const uint32_t chips = 0x744ac39b;  // bit k = chip k of symbol 0
    runs = false;
    cyw_psm_stop();
    int e = cyw_radio_start();
    if (e)
        return e;
    e = cyw_radio_tune(2405 + 5 * (lower + 1 - 11));
    if (e < 0)
        return e;
    cyw_radio_gain(GAIN);
    cyw_radio_listen();
    cyw_radio_zero();
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0x8408 : 0);
        crc_table[i] = v;
    }
    for (uint32_t s = 0; s < 8; s++) {
        signs[s] = 0;
        for (uint32_t k = 0; k < 32; k++) {  // as if the symbol repeated
            uint32_t now = chips >> ((k - 4 * s) & 31), before = chips >> ((k - 1 - 4 * s) & 31);
            signs[s] |= ((now ^ before ^ k) & 1) << k;
        }
    }
    e = cyw_psm_load(split_psm, sizeof split_psm);
    if (e)
        return e;
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    REG16(MAC_CAPTURE_END) = RING - 1;  // the rest of this memory is for the results
    cyw_wait_us(500);
    cyw_psm_start();
    cyw_wait_us(2000);
    blocks = cyw_psm_report(), us = cyw_time_us();
    halves = (1 << 21) + 32 * blocks;  // the lowest bits are the place in the rings of the PSM
    memset(channels, 0, sizeof channels);
    memset(n, 0, sizeof n);
    channels[0].at = channels[1].at = halves;
    runs = true;
    return CYW_OK;
}
