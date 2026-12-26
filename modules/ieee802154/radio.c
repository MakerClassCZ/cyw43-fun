// IEEE 802.15.4 at 2.4 GHz, the radio of Thread and Zigbee, in the Wi-Fi CPU of the CYW43439 at
// 160 MHz. Receives, answers frames for its own address after 192 us, and sends what the Pico
// wants.
//
// Receiver: the ring of samples runs at 40 MS/s, and only one sample of each chip is read. The
// signs of the turns from chip to chip are compared with the 16 symbols. If none fits well, the
// symbol is done again: coherently, and a strong narrow neighbour (Bluetooth) is measured and taken
// away. That takes longer than the symbol lasts; the ring of 205 us makes up for it. Transmitter: a
// frame is put together from 8 pieces of 1 us, see cyw_radio_play_next().
//
// Built with CYW_154_PSM, the PSM looks for the start of frames, also while this CPU is busy, and
// plays the pieces: mac.py.
#include <math.h>
#include <string.h>
#include "cyw_radio.h"
#include "cyw_154_types.h"
#ifdef CYW_154_PSM
#include "cyw_psm.h"
#include "mac.psm.h"
#endif

enum {
    RING = CYW_RADIO_RING,
    US = 160,      // cycles
    RATE = 40,     // samples in 1 us
    CHIP = 20,     // samples
    SYMBOL = 640,  // samples, 32 chips, 16 us
    ACK_US = 192,  // from the end of a frame to its acknowledgement

    // Limits that were found by trying: against an ESP32-C6, in a room with Bluetooth
    LOUD = 2,   // so many times the noise is a signal
    BUSY = 8,   // so many times the noise in the channel is somebody else
    WORTH = 4,  // weaker than so many times the noise: a neighbour under it is not looked for
    NEAR = 7,   // wrong signs of 32 allowed in the preamble
    NEAR_COVERED = 5,  // the same under a neighbour
    SURE = 6,    // wrong signs of 31 that need no second look. Two symbols differ in 13 at least
    UNDER = 6,   // a neighbour is taken away when the power is so many quarters of the level
    LOUDER = 8,  // a preamble that gets so many times stronger is another frame
    THREE_OF_4 = 1800,  // so many samples behind, only three chips of four are read
    TWO_OF_4 = 4000,    // and from here on two
    AHEAD = 760,        // nobody waits for a sample further ahead
    LATEST = 7300,      // further behind, samples are overwritten before they are read
};

CYW_QUEUE(cyw_154_heard_t, frames, 32);
CYW_SHARED(volatile uint32_t, my_pan) = 0xffff;
CYW_SHARED(volatile uint32_t, my_addr) = 0xfffe;
CYW_SHARED(uint8_t, my_long[8]);            // 64-bit address, first byte on air first; zeros = none
CYW_SHARED(volatile uint32_t, ack_on) = 0;  // answer frames to these addresses
CYW_SHARED(volatile uint32_t, acks_too) = 0;  // acknowledgements go to the Pico too
CYW_SHARED(uint32_t, pending_n) = 0;  // devices with data waiting: their polls get the pending bit
CYW_SHARED(uint8_t, pending[80]);     // 10 bytes each: length 2 or 8, address, unused
CYW_SHARED(cyw_154_count_t, count);

// Bit k = chip k of symbol 0. Symbols 1 to 7 are the same turned by 4 chips each, 8 to 15 have the
// odd chips the other way round
#define CHIPS 0x744ac39bu

static int chip(uint32_t symbol, uint32_t k) {
    return (CHIPS >> ((k - 4 * (symbol & 7)) & 31) & 1) ^ (symbol >> 3 & k & 1);
}

static uint16_t crc_table[256];

static uint32_t crc(uint32_t v, uint32_t byte) {
    return v >> 8 ^ crc_table[(v ^ byte) & 255];
}

// ---- transmitter -------------------------------------------------------------------------------
// A piece goes from the peak of one odd chip to that of the next: bit 0 the chip before, bit 1 the
// even chip between, bit 2 the next odd one.

enum {
    PIECE = 40,
    LEAD_US = 54
};  // samples; making the transmitter ready takes a bit less than this

static uint32_t wave[8 * PIECE];
static uint8_t of_symbol[2][16][16];

typedef struct {  // a frame, ready to be sent
    uint32_t symbols;
    uint8_t piece[2 * 133 * 16 + 1];
#ifdef CYW_154_PSM
    uint16_t names[2 * 133 + 1];  // its symbols, for mac.py
#endif
} ready_t;

static ready_t data_ready, ack_ready;

static void make_wave(void) {
    for (int p = 0; p < 8; p++)
        for (int i = 0; i < PIECE; i++) {
            float x = 3.14159265f * i / PIECE;
            int even = p & 2 ? 1 : -1, odd = i < PIECE / 2 ? (p & 1 ? 1 : -1) : (p & 4 ? -1 : 1);
            wave[p * PIECE + i] =
                cyw_radio_word(even * CYW_RADIO_FULL * sinf(x), odd * CYW_RADIO_FULL * cosf(x));
        }
    for (int before = 0; before < 2; before++)
        for (int s = 0; s < 16; s++)
            for (int k = 0, was = before; k < 16; k++) {
                int odd = chip(s, 2 * k + 1);
                of_symbol[before][s][k] = was | chip(s, 2 * k) << 1 | odd << 2;
                was = odd;
            }
}

// f[0] = length with the checksum. About 1 us for each byte
static void make_ready(ready_t *r, const uint8_t *f) {
    uint32_t bytes = f[0] + 6, was = 1, c = 0;
    for (uint32_t b = 0; b < bytes; b++) {
        uint32_t v = b < 4 ? 0 : b == 4 ? 0xa7 : f[b - 5];
        for (int half = 0; half < 2; half++, v >>= 4) {
#ifdef CYW_154_PSM
            r->names[c] = mac_ROWS + 16 * (v & 15);
#endif
            memcpy(r->piece + 16 * c++, of_symbol[was][v & 15], 16);
            was = r->piece[16 * c - 1] >> 2;
        }
    }
    r->piece[16 * c] = was * 5 | 2;
#ifdef CYW_154_PSM
    r->names[c] = mac_ROWS + 16 * 16;
#endif
    r->symbols = c;
}

static void listen(void) {
    cyw_radio_listen();
    cyw_wait_us(9);  // until look() finds new samples only
}

static uint32_t sent_at;  // cycles at the end of the last frame sent

#ifdef CYW_154_PSM
enum {
    PSM_WATCHES = 1,
    PSM_SENDS = 2,
    ORDER_TAKES = 140,  // cycles from the look at the clock to the air, with a delay of 0
};

static uint32_t psm_does = PSM_WATCHES | PSM_SENDS;

static void transmit_psm(const ready_t *r, uint32_t t) {
    cyw_psm_write(mac_NAMES, r->symbols + 1, r->names);
    if ((int32_t)(t - cyw_cycles()) < (LEAD_US + 2) * US)
        t = cyw_cycles() + (LEAD_US + 2) * US;
    while ((int32_t)(cyw_cycles() - (t - LEAD_US * US)) < 0) {
    }
    uint32_t was = cyw_lock();
    sent_at = t + r->symbols * 16 * US;
    cyw_radio_play_load(0, 8 * PIECE, wave);
    uint32_t first = PIECE * r->piece[0];
    if (cyw_radio_play_on(first, first + PIECE - 1) == CYW_OK) {
        cyw_psm_put(mac_ORDER, r->symbols);
        int32_t d = t - cyw_cycles() - ORDER_TAKES;
        cyw_psm_put(mac_DELAY, d > 4 ? d / 4 : 1);
        cyw_psm_resume();
        cyw_unlock(was);
        while ((int32_t)(cyw_cycles() - sent_at - US) < 0) {  // each look at the MAC delays the PSM
        }
        was = cyw_lock();
        if (cyw_psm_get(mac_ORDER)) {  // it should be done
            count.late++;
            cyw_psm_put(mac_ORDER, 0);
            cyw_psm_stop();
            cyw_psm_start();
        }
        cyw_psm_pause();
        cyw_radio_play_off();
    }
    listen();
    cyw_psm_resume();
    cyw_unlock(was);
}
#endif

static void transmit(const ready_t *r, uint32_t t) {  // on air at t, or as soon as it can
#ifdef CYW_154_PSM
    cyw_psm_pause();
    if (psm_does & PSM_SENDS) {
        transmit_psm(r, t);
        return;
    }
#endif
    if ((int32_t)(t - cyw_cycles()) < (LEAD_US + 2) * US)
        t = cyw_cycles() + (LEAD_US + 2) * US;
    while ((int32_t)(cyw_cycles() - (t - LEAD_US * US)) < 0) {
    }
    uint32_t was = cyw_lock();
    sent_at = t + r->symbols * 16 * US;
    cyw_radio_play_load(0, 8 * PIECE, wave);
    uint32_t first = PIECE * r->piece[0];
    if (cyw_radio_play_on(first, first + PIECE - 1) == CYW_OK) {
        while ((int32_t)(cyw_cycles() - t) < 0) {
        }
        cyw_radio_play_start();
        t += US / 4;
        for (uint32_t i = 0; i < 16 * r->symbols; i++, t += US) {
            uint32_t last = PIECE * r->piece[i] + PIECE - 1, next = PIECE * r->piece[i + 1];
            int32_t d = cyw_cycles() - t;
            if (d > US / 2)
                count.late++;
            while (d < 0)
                d = cyw_cycles() - t;
            cyw_radio_play_next(last, next);
        }
        while ((int32_t)(cyw_cycles() - t - US / 2) < 0) {  // half a piece more: the last odd chip
        }
        cyw_radio_play_off();
    }
    listen();
#ifdef CYW_154_PSM
    cyw_psm_resume();
#endif
    cyw_unlock(was);
}

// ---- noise -------------------------------------------------------------------------------------

#define I      cyw_radio_i40
#define Q      cyw_radio_q40
#define newest cyw_radio_newest
#define sample cyw_radio_sample

static int dc_i, dc_q;         // the zero of the receiver, * 1024
static uint32_t noise, level;  // mean power of a sample; level is 4 times that after quarters()
static uint32_t strength;      // of the last frame, as noise
static uint32_t blocks, in_block, sum_block, lowest;

static uint32_t look(void) {  // power over the last 8 us
    uint32_t at = newest() - 330, e = 0;
    int a = dc_i >> 10, b = dc_q >> 10, x = 0, y = 0;
    for (int i = 0; i < 16; i++, at += 20) {
        uint32_t w = sample(at);
        int p = I(w), q = Q(w);
        x += p, y += q, p -= a, q -= b;
        e += p * p + q * q;
    }
    e /= 16;
    if (e < noise * 2) {
        dc_i += (x * 64 - dc_i) >> 6;
        dc_q += (y * 64 - dc_q) >> 6;
    }
    // The noise is the quietest of 128 blocks of 16 looks, some 15 ms: it goes up as well as down,
    // so a new neighbour cannot block us for ever
    sum_block += e < 1u << 26 ? e : 1u << 26;
    if (++in_block == 16) {
        if (sum_block < lowest)
            lowest = sum_block;
        in_block = sum_block = 0;
        if (++blocks == 128) {
            noise = lowest / 15 + 1;
            lowest = ~0u;
            blocks = 0;
        }
    }
    return e;
}

static void find_noise(void) {  // after a change of gain or channel
    listen();
    cyw_radio_zero();
    cyw_wait_us(420);
    noise = 1u << 28;
    for (int i = 0; i < 400; i++)
        look();
    in_block = sum_block = blocks = 0;
    lowest = ~0u;
    while (noise == 1u << 28)
        look();
}

static uint32_t
channel_power(void) {  // the last 4 us within about 1 MHz of the carrier, like look()
    uint32_t w[160], e = 0;
    cyw_radio_samples((newest() - 164) % RING, 160, w);
    int a = dc_i >> 10, b = dc_q >> 10;
    for (int k = 0; k < 160; k += 20) {
        int x = 0, y = 0;
        for (int i = k; i < k + 20; i++)
            x += I(w[i]) - a, y += Q(w[i]) - b;
        x /= 16, y /= 16;
        e += x * x + y * y;
    }
    return e / 8;
}

// ---- receiver ----------------------------------------------------------------------------------

static uint32_t behind(uint32_t at) {  // how old sample `at` is
    uint32_t d = (newest() - at) % RING;
    return d > RING - AHEAD ? 0 : d;
}

static void wait_for(uint32_t at) {  // until sample `at` is there
    while ((newest() - at) % RING > RING - AHEAD) {
    }
}

static uint32_t bits(uint32_t v) {
    v -= v >> 1 & 0x55555555;
    v = (v & 0x33333333) + (v >> 2 & 0x33333333);
    return ((v + (v >> 4)) & 0x0f0f0f0f) * 0x01010101u >> 24;
}

static int16_t cosines[256];  // * 4096

static inline int cosine(int a) {  // 65536 = a turn
    return cosines[(a >> 8) & 255];
}

static inline int sine(int a) {
    return cosines[((a >> 8) - 64) & 255];
}

static int angle(int y, int x) {
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    while ((ax | ay) >> 14)
        ax >>= 1, ay >>= 1;
    if (!(ax | ay))
        return 0;
    int swap = ay > ax, r = swap ? (ax << 14) / ay : (ay << 14) / ax;
    int a = (r * (8192 + ((2847 * (16384 - r)) >> 14))) >> 14;
    if (swap)
        a = 16384 - a;
    if (x < 0)
        a = 32768 - a;
    return y < 0 ? -a : a;
}

static int angle64(int64_t y, int64_t x) {
    while (x >> 30 != x >> 31 || y >> 30 != y >> 31)
        x >>= 1, y >>= 1;
    return angle(y, x);
}

static uint32_t signs[8];  // bit k: which way it turns from chip k - 1 to chip k, 1 = forwards

// The last symbol: twice I in the low half, twice Q in the high half, without the zero
static uint32_t raw[32];
static uint32_t wrong;  // signs that did not fit

static inline int raw_i(uint32_t w) {
    return (int32_t)(w << 16) >> 17;
}

static inline int raw_q(uint32_t w) {
    return (int32_t)w >> 17;
}

static int turn;  // of the carrier offset during a symbol, 65536 = once, 62.5 kHz
static int16_t turn_c[32], turn_s[32];

static void set_turn(int t) {
    turn = t;
    for (int k = 0; k < 32; k++) {
        int a = -(t * k / 32);
        turn_c[k] = cosine(a), turn_s[k] = sine(a);
    }
}

static int shift;  // makes the signal some 200 high

static void set_shift(uint32_t power) {
    shift = 7;
    while (power > 200 * 200 / 1024 * 2 && shift < 17)
        power >>= 2, shift++;
}

// The signs of the turns before the chips of a symbol whose first peak is at sample `at`
__attribute__((noinline, optimize("O3"))) static uint32_t turns(uint32_t at) {
    int a = dc_i >> 10, b = dc_q >> 10;
    uint32_t v = 0, w = sample(at - CHIP), *to = raw;
    int pi = I(w) - a, pq = Q(w) - b;
    at = at * 4 & (4 * RING - 1);
    REG32(MAC_SAMPLE_ADDR) = at;
    for (int k = 0; k < 32; k++) {
        uint32_t x = REG32(MAC_SAMPLE_DATA);
        at = (at + 4 * CHIP) & (4 * RING - 1);
        REG32(MAC_SAMPLE_ADDR) = at;  // the next one is on its way while we calculate
        int i = I(x) - a, q = Q(x) - b;
        *to++ = (uint32_t)(i * 2 & 0xffff) | (uint32_t)q << 17;
        v = v >> 1 | ((uint32_t)(i * pq - q * pi) & 0x80000000u);
        pi = i, pq = q;
    }
    return v;
}

// Two halves of 16 bits in a word
#define PAIR(re, im)  (uint32_t)(((re) << 16) + (im))
#define SIGN2(k)      ((CHIPS >> ((k) & 31) & 1) | (CHIPS >> (((k) + 2) & 31) & 1) << 1)
#define G(t, g, n, o) t[g][SIGN2(4 * ((g) - (n)) + (o))]
#define ALL(t, n, o)                                                                               \
    G(t, 0, n, o) + G(t, 1, n, o) + G(t, 2, n, o) + G(t, 3, n, o) + G(t, 4, n, o) +                \
        G(t, 5, n, o) + G(t, 6, n, o) + G(t, 7, n, o)
#define TRY(w, name)                                                                               \
    do {                                                                                           \
        uint32_t x_ = (w);                                                                         \
        int im = (int16_t)x_, re = (int32_t)(x_ - im) >> 16;                                       \
        uint32_t m = (uint32_t)(re * re) + (uint32_t)(im * im);                                    \
        if (m > top)                                                                               \
            second = top, top = m, s = name;                                                       \
        else if (m > second)                                                                       \
            second = m;                                                                            \
    } while (0)
#define ONE(n)                                                                                     \
    do {                                                                                           \
        uint32_t e = ALL(even, n, 0), o = ALL(odd, n, 1);                                          \
        TRY(e + o, n);                                                                             \
        TRY(e - o, n + 8);                                                                         \
    } while (0)

// y: the chips turned to one axis -> the most likely symbol
__attribute__((noinline, optimize("O3"))) static uint32_t best_symbol(const uint32_t *y) {
    uint32_t even[8][4], odd[8][4], top = 0, second = 0, s = 0;
    for (int g = 0; g < 8; g++, y += 4) {
        uint32_t a = y[0] + y[2], b = y[0] - y[2], c = y[1] + y[3], d = y[1] - y[3];
        even[g][3] = a, even[g][0] = -a, even[g][1] = b, even[g][2] = -b;
        odd[g][3] = c, odd[g][0] = -c, odd[g][1] = d, odd[g][2] = -d;
    }
    ONE(0);
    ONE(1);
    ONE(2);
    ONE(3);
    ONE(4);
    ONE(5);
    ONE(6);
    ONE(7);
    wrong = second > top / 4 * 3 ? 9 : 0;
    return s;
}

// The carrier offset off, and odd chips back by a quarter of a turn
static inline uint32_t straight(int i, int q, int k) {
    int c = turn_c[k], s = turn_s[k], x = (i * c - q * s) >> shift, y = (i * s + q * c) >> shift;
    return k & 1 ? PAIR(y, -x) : PAIR(x, y);
}

static uint32_t coherent(void) {  // a second, better look at the symbol in raw[]
    static uint32_t y[32];
    for (int k = 0; k < 32; k++)
        y[k] = straight(raw_i(raw[k]), raw_q(raw[k]), k);
    return best_symbol(y);
}

static bool covered;          // the last symbol lay under a strong neighbour
static int near_co, near_si;  // how far that turns in 25 ns, 4096 = 1
static int near_i, near_q;    // what is left of the zero after it is taken away
static uint32_t near_power;
static bool known;  // these are from a symbol wholly covered

// The same with a strong narrow neighbour (Bluetooth) taken away: samples 25 ns apart show how far
// it turns, that much of the first is taken from the second. A very strong one also moves the zero
// of the receiver, so the turn comes from differences, and the mean is taken for zero. Goes by
// quarters: where the neighbour begins or ends, either the clean or the covered ones are used.
__attribute__((noinline, optimize("O3"))) static uint32_t uncover(uint32_t at) {
    static uint32_t y[32], z0[32], z1[32], z2[8];
    int a = dc_i >> 10, b = dc_q >> 10;
    uint32_t e[4], most = 0, *u = z0, *v = z1;
    at = at * 4 & (4 * RING - 1);
    REG32(MAC_SAMPLE_ADDR) = at;
    for (int g = 0; g < 8; g++) {
        uint32_t p = 0;
        for (int k = 0; k < 4; k++) {
            uint32_t w = *u++ = REG32(MAC_SAMPLE_DATA);
            *v++ = REG32(MAC_SAMPLE_DATA);
            if (!k)
                z2[g] = REG32(MAC_SAMPLE_DATA);
            at = (at + 4 * CHIP) & (4 * RING - 1);
            REG32(MAC_SAMPLE_ADDR) = at;
            int i = I(w) - a, q = Q(w) - b;
            p += (uint32_t)(i * i + q * q) >> 3;
        }
        if (g & 1)
            e[g / 2] += p;
        else
            e[g / 2] = p;
        if (e[g / 2] > most)
            most = e[g / 2];
    }
    uint32_t much = level * UNDER >> 2, hot = 0, clean = 0, nh = 0, nc = 0;
    const int16_t *rc = turn_c, *rs = turn_s;
    int sh = shift;
    if (most < level * 6) {  // a weak one: no edges
        if (e[0] + e[1] + e[2] + e[3] > 3 * much)
            hot = 15, nh = 4;
        else
            clean = 15, nc = 4;
    } else {
        for (int g = 0; g < 4; g++) {
            if (e[g] <= much)
                clean |= 1u << g, nc++;
            else if (e[g] >= most / 2)
                hot |= 1u << g, nh++;
        }
    }
    covered = nh == 4 || e[3] > much;
    known = false;
    if (nc >= 2 && nc >= nh) {
        for (int k = 0; k < 32; k++)
            y[k] = clean >> k / 8 & 1 ? straight(I(z0[k]) - a, Q(z0[k]) - b, k) : 0;
        return best_symbol(y);
    }
    int a0 = 0, b0 = 0, a1 = 0, b1 = 0, re = 0, im = 0;
    for (int k = 0; k < 32; k++) {
        if (!(hot >> k / 8 & 1))
            continue;
        int i = I(z0[k]), q = Q(z0[k]), x = I(z1[k]), z = Q(z1[k]);
        a0 += i, b0 += q, a1 += x, b1 += z;
        if (!(k & 3)) {
            int g = I(z2[k / 4]) - x, h = Q(z2[k / 4]) - z;
            x -= i, z -= q;
            re += (g * x + h * z) >> 2, im += (h * x - g * z) >> 2;
        }
    }
    a0 /= (int)nh * 8, b0 /= (int)nh * 8, a1 /= (int)nh * 8, b1 /= (int)nh * 8;
    int t = angle(im, re), rest = (int8_t)t, c = cosine(t + 128), d = sine(t + 128);
    int co = c - ((d * rest * 201) >> 21),
        si = d + ((c * rest * 201) >> 21);  // finer than the table
    if (t < 1500 && t > -1500)
        co = si = 0;  // less than 0.6 MHz beside us
    else
        count.cancelled++;
    near_co = co, near_si = si;
    near_i = a1 - ((a0 * co - b0 * si) >> 12), near_q = b1 - ((a0 * si + b0 * co) >> 12);
    near_power = most;
    known = nh == 4;
    for (int k = 0; k < 32; k++) {
        if (!(hot >> k / 8 & 1)) {
            y[k] = 0;
            continue;
        }
        int i = I(z0[k]), q = Q(z0[k]);
        int x = I(z1[k]) - ((i * co - q * si) >> 12) - near_i;
        int z = Q(z1[k]) - ((i * si + q * co) >> 12) - near_q;
        int f = (x * rc[k] - z * rs[k]) >> sh, g = (x * rs[k] + z * rc[k]) >> sh;
        y[k] = k & 1 ? PAIR(g, -f) : PAIR(f, g);
    }
    return best_symbol(y);
}

// The last chip is finished while the second sample of the next one is on its way
#define FINISH(k, odd)                                                                             \
    do {                                                                                           \
        int c_ = rc[k], s_ = rs[k], f = (x * c_ - z * s_) >> sh, g = (x * s_ + z * c_) >> sh;      \
        w[k] = odd ? PAIR(g, -f) : PAIR(f, g);                                                     \
    } while (0)
#define TAKE(chips, between)                                                                       \
    do {                                                                                           \
        uint32_t p = *data;                                                                        \
        int i = I(p), q = Q(p);                                                                    \
        between;                                                                                   \
        p = *data;                                                                                 \
        at = (at + 4 * CHIP * (chips)) & (4 * RING - 1);                                           \
        *port = at;                                                                                \
        x = I(p) - ((i * co - q * si) >> 12) - zi, z = Q(p) - ((i * si + q * co) >> 12) - zq;      \
        sx += x, sz += z;                                                                          \
    } while (0)
#define TAKE_AND_LOOK(chips, between)                                                              \
    do {                                                                                           \
        uint32_t p = *data;                                                                        \
        int i = I(p), q = Q(p);                                                                    \
        between;                                                                                   \
        p = *data;                                                                                 \
        at = (at + 4 * CHIP * (chips)) & (4 * RING - 1);                                           \
        *port = at;                                                                                \
        x = I(p) - ((i * co - q * si) >> 12) - zi, z = Q(p) - ((i * si + q * co) >> 12) - zq;      \
        sx += x, sz += z;                                                                          \
        i -= a, q -= b;                                                                            \
        re += (x * i + z * q) >> 6, im += (z * i - x * q) >> 6;                                    \
        uint32_t e = (uint32_t)(i * i + q * q);                                                    \
        sp += e >> 6;                                                                              \
        if (e < low)                                                                               \
            low = e;                                                                               \
    } while (0)

// Goes on under the same neighbour: 25 us for a symbol of 16 (measured). Far behind it takes chips 1 and
// 2 of every four: 3 dB less, but the symbols differ as much. false = the neighbour has changed
__attribute__((noinline, optimize("O3"))) static bool under_same(uint32_t at, uint32_t *s) {
    static uint32_t y[32];
    int a = dc_i >> 10, b = dc_q >> 10, co = near_co, si = near_si, zi = near_i, zq = near_q;
    int sh = shift;
    uint32_t late = behind(at), few = late > TWO_OF_4, low = ~0u;
    const int16_t *rc = turn_c, *rs = turn_s;
    volatile uint32_t *port = &REG32(MAC_SAMPLE_ADDR), *data = &REG32(MAC_SAMPLE_DATA);
    at = (at + (few ? CHIP : 0)) * 4 & (4 * RING - 1);
    *port = at;
    uint32_t *w = y, sp = 0;
    int sx = 0, sz = 0, re = 0, im = 0, x = 0, z = 0;
    if (few) {
        for (int g = 0; g < 8; g++, w += 4, rc += 4, rs += 4) {
            TAKE_AND_LOOK(1, if (g) FINISH(-2, 0));
            TAKE(3, FINISH(1, 1));
            w[0] = w[3] = 0;
        }
        FINISH(-2, 0);
    } else if (late > THREE_OF_4) {  // 20 us; with two chips of four 17
        for (int g = 0; g < 8; g++, w += 4, rc += 4, rs += 4) {
            TAKE_AND_LOOK(1, if (g) FINISH(-2, 0));
            TAKE(1, FINISH(0, 0));
            TAKE(2, FINISH(1, 1));
            w[3] = 0;
        }
        FINISH(-2, 0);
    } else {
        for (int g = 0; g < 8; g++, w += 4, rc += 4, rs += 4) {
            TAKE_AND_LOOK(1, if (g) FINISH(-1, 1));
            TAKE(1, FINISH(0, 0));
            TAKE(1, FINISH(1, 1));
            TAKE(1, FINISH(2, 0));
        }
        FINISH(-1, 1);
    }
    if (low < near_power / 16)
        return false;  // a weak one may as well be gone, taking it away does no harm then
    covered = sp * 8 > level + level / 4;  // else it is gone, back to the quick way
    if (sp > level * 8) {  // 18 dB above us. Under a weaker one our own signal would pull it away
        if (co | si)
            near_co += re * 1024 / (int)sp * 2, near_si += im * 1024 / (int)sp * 2;
        if (late <= THREE_OF_4)
            near_i += sx / 64, near_q += sz / 64;
    }
    *s = best_symbol(y);
    return true;
}

static uint32_t symbol(uint32_t at) {
    bool time = behind(at) < LATEST - 1000;
    if (covered && (known || time)) {  // no time for a first look that will not do
        uint32_t s;
        count.twice++;
        if (known && under_same(at, &s))
            return s;
        if (behind(at) < LATEST - 1000)
            return uncover(at);
    }
    uint32_t v = turns(at) >> 1, best = 99, s = 0;  // the first turn depends on the symbol before
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t d = bits(v ^ signs[i] >> 1);
        if (d < best)
            best = d, s = i;
        if (31 - d < best)
            best = 31 - d, s = i + 8;
    }
    wrong = best;
    if (best > SURE && behind(at) < LATEST - 1000) {
        uint32_t p = 0;
        count.twice++;
        for (int k = 0; k < 32; k += 4) {
            int i = raw_i(raw[k]), q = raw_q(raw[k]);
            p += (uint32_t)(i * i + q * q) >> 3;
        }
        s = p > level * UNDER >> 2 ? uncover(at) : coherent();
    }
    return s;
}

static bool rough;  // found under a neighbour: carrier offset and level are to be measured again

// Looks for the preamble in the 17 us from sample `at` on. Returns the peak of the first chip of a
// symbol after that, or -1
__attribute__((optimize("O3"))) static int find(uint32_t at) {
    static int si[66], sq[66], d[64];
    static uint32_t w1[66];
    int a = dc_i >> 10, b = dc_q >> 10, o = 0;
    uint32_t ref = signs[0], best = 99;
    rough = false;
    for (int i = 0; i < 66; i++) {
        uint32_t p = (at + i * CHIP / 2) % RING;
        wait_for((p + 1) % RING);
        uint32_t w = sample(p);
        si[i] = I(w) - a, sq[i] = Q(w) - b;
    }
    for (int pass = 0;; pass++) {
        uint32_t v[2] = {0}, e = 0;
        for (int i = 0; i < 64; i++) {
            d[i] = sq[i + 2] * si[i] - si[i + 2] * sq[i];
            v[i & 1] |= (uint32_t)(d[i] > 0) << (i >> 1);
            e += (uint32_t)(si[i] * si[i] + sq[i] * sq[i]) >> 6;
        }
        if (!pass)
            level = strength = e;
        // turn i ends at sample at + 10 * i + 20; v rotated by r fits signs[0] when chip k is turn
        // k + r
        for (int i = 0; i < 64; i++) {
            uint32_t r = i >> 1, x = v[i & 1];
            if (r)
                x = x >> r | x << (32 - r);
            x = bits(x ^ ref);
            if (x < best)
                best = x, o = i;
        }
        if (best <= (pass ? NEAR_COVERED : NEAR)) {
            if (pass)
                break;
            // 10 MHz beside us looks the same at one sample a chip, but turns a quarter in 25 ns
            int re = 0, im = 0;
            for (int i = 0; i < 64; i += 4) {
                uint32_t w = sample(at + i * CHIP / 2 + 1);
                int x = I(w) - a, y = Q(w) - b;
                re += (x * si[i] + y * sq[i]) >> 2, im += (y * si[i] - x * sq[i]) >> 2;
            }
            if (re < 0 || im > re || im < -re) {
                count.beside++;
                return -1;
            }
            break;
        }
        if (pass || level < noise * WORTH)
            return -1;
        // Perhaps a strong neighbour covers it, see uncover()
        int re = 0, im = 0, a0 = 0, b0 = 0, a1 = 0, b1 = 0;
        for (int i = 0; i < 66; i++) {
            w1[i] = sample(at + i * CHIP / 2 + 1);
            a0 += si[i], b0 += sq[i], a1 += I(w1[i]) - a, b1 += Q(w1[i]) - b;
        }
        a0 /= 66, b0 /= 66, a1 /= 66, b1 /= 66;
        for (int i = 0; i < 64; i += 4) {
            uint32_t w = sample(at + i * CHIP / 2 + 2);
            int x = I(w1[i]) - a - si[i], y = Q(w1[i]) - b - sq[i];
            int g = I(w) - I(w1[i]), h = Q(w) - Q(w1[i]);
            re += g * x + h * y, im += h * x - g * y;
        }
        int t = angle(im, re), c = cosine(t), s = sine(t);
        if (t < 2500 && t > -2500)
            return -1;  // 1 MHz beside us: nothing to win, and a frame may begin meanwhile
        for (int i = 0; i < 66; i++) {
            int x = si[i] - a0, y = sq[i] - b0;
            si[i] = I(w1[i]) - a - a1 - ((x * c - y * s) >> 12);
            sq[i] = Q(w1[i]) - b - b1 - ((x * s + y * c) >> 12);
        }
        rough = true;
    }
    int s[3];  // the turns are strongest between the peaks: finer timing
    for (int j = 0; j < 3; j++) {
        s[j] = 0;
        for (int k = 0; k < 32; k++) {
            int x = d[(o + j - 1 + 2 * k) & 63] >> 5;
            s[j] += ref >> k & 1 ? x : -x;
        }
    }
    int curve = 2 * s[1] - s[0] - s[2], fine = 0, dot = 0;
    if (curve > 0)
        fine = (int64_t)(s[2] - s[0]) * (CHIP / 2) / (2 * (int64_t)curve);
    if (fine > CHIP / 4)
        fine = CHIP / 4;
    if (fine < -CHIP / 4)
        fine = -CHIP / 4;
    for (int k = 0; k < 32; k++) {
        int i = (o + 2 * k) & 63, x = (si[i + 2] * si[i] + sq[i + 2] * sq[i]) >> 5;
        dot += ref >> k & 1 ? x : -x;
    }
    set_shift(level);
    set_turn(angle(-dot, s[1]) * 32);  // more or less than a quarter a chip: the carrier offset
    return (at + o * (CHIP / 2) + CHIP + fine) % RING;
}

// ---- frames ------------------------------------------------------------------------------------

static uint8_t in[132];     // the last frame, in[0] = length with the checksum
static uint32_t frame_end;  // cycles
static uint32_t errors;
static int slip;  // samples * 65536 owed to the clock of the other side

static uint32_t next_symbol(uint32_t *at) {
    wait_for((*at + SYMBOL - CHIP) % RING);
    uint32_t s = symbol(*at);
    slip -=
        turn / 61;  // carrier and chips come from one crystal: 640 samples * 62.5 kHz / 2450 MHz
    int whole = slip >> 16;
    slip -= whole << 16;
    *at = (*at + SYMBOL + whole) % RING;
    return s;
}

static int64_t quarter_r, quarter_q;  // turn from quarter to quarter of a symbol: 250 kHz of range
static int last_r, last_q;

// raw[] as a symbol of the preamble: its sum, and into quarter_...; returns the power
static uint32_t quarters(int *r, int *q) {
    int hr = 0, hq = 0;
    uint32_t e = 0;
    *r = *q = 0;
    for (int i = 0; i < 32; i += 2) {  // all chips turned to one axis
        int x = raw_i(raw[i]), z = raw_q(raw[i]), u = raw_q(raw[i + 1]), v = -raw_i(raw[i + 1]);
        e += (uint32_t)(x * x + z * z) >> 4;
        if (CHIPS >> i & 1)
            hr += x, hq += z;
        else
            hr -= x, hq -= z;
        if (CHIPS >> i & 2)
            hr += u, hq += v;
        else
            hr -= u, hq -= v;
        if ((i & 6) == 6) {
            quarter_r += (int64_t)hr * last_r + (int64_t)hq * last_q;
            quarter_q += (int64_t)hq * last_r - (int64_t)hr * last_q;
            last_r = hr, last_q = hq, *r += hr, *q += hq, hr = hq = 0;
        }
    }
    return e;
}

static bool no_start(void) {
    count.no_start++;
    return false;
}

static bool frame(uint32_t at) {  // a whole frame with the right checksum -> in[], true
    int p = find(at);
    if (p < 0)
        return false;
    uint32_t a = p, s, k = 0, missed = 0;
    int seen = 0, was_r = 0, was_q = 0, r, q;
    int64_t sr = 0, sq = 0;
    quarter_r = quarter_q = last_r = last_q = 0;
    errors = 0, slip = 32768, covered = known = false;
    if (!rough) {  // find() may have measured the level where the frame only began
        wait_for((a + SYMBOL - CHIP) % RING);
        turns(a);
        uint32_t e = quarters(&r, &q);
        if (e > level)
            level = e, strength = e / 4, set_shift(level);
        set_turn(4 * angle64(quarter_q, quarter_r));
        last_r = last_q = 0;
    }
    while (true) {  // the rest of the preamble: carrier offset from symbol to symbol, and the level
        s = next_symbol(&a);
        if (s && s != 7 && !missed) {  // one of them may be wrong
            missed++, k++;
            was_r = was_q = last_r = last_q = 0;
            continue;
        }
        if (s)
            break;
        if (++k > 9)
            return no_start();
        uint32_t e = quarters(&r, &q);
        if (e > level * LOUDER && !rough && !covered)
            return false;
        if (e > level * 2 || covered || wrong > NEAR) {
            was_r = was_q = last_r = last_q = 0;
            continue;
        }
        if (e < level)
            level = e, strength = e / 4, set_shift(level);
        if (was_r | was_q) {
            sr += (int64_t)r * was_r + (int64_t)q * was_q;
            sq += (int64_t)q * was_r - (int64_t)r * was_q;
            seen++;
        }
        was_r = r, was_q = q;
    }
    if (quarter_r | quarter_q) {
        int c = 4 * angle64(quarter_q, quarter_r);
        set_turn(seen ? c + (int16_t)(angle64(sq, sr) - c) : c);
    }
    if (s != 7 || next_symbol(&a) != 10)
        return no_start();
    in[0] = next_symbol(&a);
    in[0] |= next_symbol(&a) << 4;
    in[0] &= 127;
    if (in[0] < 5)
        return no_start();
    uint32_t v = 0, lost = 0;
    for (uint32_t i = 1; i <= in[0]; i++) {
        uint32_t byte = next_symbol(&a);
        errors += wrong;
        byte |= next_symbol(&a) << 4;
        errors += wrong;
        in[i] = byte;
        v = crc(v, byte);
        lost = wrong > SURE && !covered ? lost + 1 : 0;
        if (lost > 11)  // that was no frame, or its sender stopped
            return no_start();
        if (behind(a) > LATEST) {
            count.behind++;
            return false;
        }
    }
    uint32_t c = cyw_cycles(), now = newest();
    int past = (int)((now - a) << 19) >> 19;
    if (behind(a))
        past = behind(a);
    frame_end = c - past * (US / RATE);
    if (v)  // the checksum included, zero is left
        count.bad++;
    else
        count.good++;
    return !v;
}

// Data or a command that wants an answer, to this address. Returns the first byte of the answer, or
// 0
static uint32_t answer(void) {
    uint32_t type = in[1] & 7, to = in[2] >> 2 & 3, from = in[2] >> 6, o = 6 + (to == 3 ? 8 : 2);
    uint32_t ack = 2, pan = in[4] | in[5] << 8;
    if (in[0] < 11 || (type != 1 && type != 3) || !(in[1] & 0x20) || (in[2] >> 4 & 3) > 1 ||
        to < 2 || (pan != my_pan && pan != 0xffff) || in[0] < o + 1)
        return 0;
    if (to == 2 && (in[6] | in[7] << 8) != my_addr)
        return 0;
    if (to == 3) {
        uint32_t any = 0, other = 0;
        for (int i = 0; i < 8; i++)
            any |= my_long[i], other |= my_long[i] ^ in[6 + i];
        if (!any || other)
            return 0;
    }
    if (type == 3 && from > 1) {  // mostly a sleeping device asking for its data
        uint32_t l = from == 3 ? 8 : 2, count = pending_n < 8 ? pending_n : 8;
        if (!(in[1] & 0x40))
            o += 2;
        for (uint32_t i = 0; i < count && o + l <= in[0] + 1u; i++) {
            uint32_t other = pending[10 * i] ^ l;
            for (uint32_t j = 0; j < l; j++)
                other |= pending[10 * i + 1 + j] ^ in[o + j];
            if (!other)
                ack |= 0x10;
        }
    }
    return ack;
}

#ifdef CYW_154_PSM
static uint32_t seen;  // the last report of the PSM

static void give_zero(void) {
    cyw_psm_put(mac_ZERO_I, dc_i >> 7);  // * 8
    cyw_psm_put(mac_ZERO_Q, dc_q >> 7);
}

static bool caught_psm(void) {
    static uint32_t looked, loud, left;
    uint32_t c = cyw_psm_report();
    if (c != seen) {
        seen = c;
        bool ok = frame((cyw_psm_get(mac_PLACE) - 690) % RING);
        if (ok)
            seen = cyw_psm_report();  // what it saw inside of the frame
        return ok;
    }
    // The noise and the zero, 16 looks in a row: they fit between the bursts of a neighbour. If it
    // was not quiet for 8 ms the zero has moved: all the time then
    if (!left && (loud > 80 || cyw_cycles() - looked > 1600 * US))
        left = 16, looked = cyw_cycles();
    if (left) {
        left--;
        loud = look() < noise * 2 ? 0 : loud + 1;
        give_zero();
    } else {
        cyw_wait_us(2);
    }
    return false;
}

// what: PSM_WATCHES + PSM_SENDS, after start(). It does both unless you say so
CYW_CALL(void, use_psm, uint32_t what) {
    cyw_psm_pause();
    psm_does = what;
    cyw_psm_put(mac_WATCH, what & PSM_WATCHES);
    give_zero();
    cyw_psm_resume();
    seen = cyw_psm_report();
}

static int start_psm(void) {
    int e = cyw_psm_load(mac_psm, sizeof mac_psm);
    if (e)
        return e;
    uint32_t reversed = 0;
    for (int i = 0; i < 32; i++)
        reversed |= (signs[0] >> i & 1) << (31 - i);
    cyw_psm_put(mac_SYMBOL, reversed);
    cyw_psm_put(mac_SYMBOL + 1, reversed >> 16);
    cyw_psm_put(mac_LIMIT_32, 12);
    cyw_psm_put(mac_LIMIT_128, 38);
    for (uint32_t s = 0; s < 17; s++)
        for (uint32_t k = 0; k < 16; k++)
            cyw_psm_put(mac_ROWS + 16 * s + k, PIECE * (s < 16 ? of_symbol[0][s][k] : 2));
    cyw_psm_start();
    use_psm(psm_does);
    return CYW_OK;
}
#endif

static bool hear(void) {  // one look; true = a frame is in in[]
#ifdef CYW_154_PSM
    if (psm_does & PSM_WATCHES ? !caught_psm() : look() < noise * LOUD || !frame(newest()))
#else
    if (look() < noise * LOUD || !frame(newest()))
#endif
        return false;
    cyw_154_heard_t h = {.ms = cyw_time_ms(), .level = strength, .noise = noise, .errors = errors};
    h.us = cyw_time_us() - (cyw_cycles() - frame_end) / US;
    uint32_t a = ack_on ? answer() : 0;
    if (a) {
        uint8_t f[6] = {5, a, 0, in[3]};
        uint32_t c = crc(crc(crc(0, f[1]), f[2]), f[3]);
        f[4] = c, f[5] = c >> 8;
        make_ready(&ack_ready, f);
        transmit(&ack_ready, frame_end + ACK_US * US);
        h.answered = a;
        count.acks++;
    }
    if ((in[1] & 7) != 2 || acks_too) {
        h.dbm = cyw_radio_dbm(strength);  // after the answer, that must not wait
        memcpy(h.data, in, 128);
        cyw_push(frames, &h);
    }
    return true;
}

// ---- for the Pico ------------------------------------------------------------------------------

static uint32_t dice(uint32_t sides) {
    static uint32_t v = 1;
    v = v * 1664525 + 1013904223 + cyw_cycles();
    return (v >> 16) % sides;
}

static bool channel_free(cyw_154_sent_t *r) {  // waits for it by the rules of the standard (CSMA-CA)
    for (uint32_t exponent = 3, round = 0; round < 5; round++) {
        uint32_t t = cyw_cycles(), w = dice(1u << exponent) * 320 * US;
        do
            hear();
        while (cyw_cycles() - t < w);
        bool busy = false;
        t = cyw_cycles();
        do
            busy |= channel_power() > noise * BUSY;
        while (cyw_cycles() - t < 128 * US);
        if (!busy)
            return true;
        r->busy++;
        hear();
        if (exponent < 5)
            exponent++;
    }
    return false;
}

// f[0] = length with the checksum, 5 to 127; the checksum is made here. tries: how often in all
CYW_CALL(void, send, const uint8_t f[128], uint32_t tries, bool listen_first, cyw_154_sent_t *r) {
    static uint8_t o[128];
    memset(r, 0, sizeof *r);
    if (f[0] < 5 || f[0] > 127) {
        r->failed = 2;
        return;
    }
    memcpy(o, f, 128);
    uint32_t l = o[0] - 2, c = 0;
    for (uint32_t i = 1; i <= l; i++)
        c = crc(c, o[i]);
    o[l + 1] = c, o[l + 2] = c >> 8;
    make_ready(&data_ready, o);  // now, as nobody listens between channel_free() and the frame
    while (r->tries < tries) {
        if (listen_first && !channel_free(r)) {
            r->failed = 1;
            return;
        }
        r->tries++;
        transmit(&data_ready, cyw_cycles());
        count.sent++;
        if (!(o[1] & 0x20)) {
            r->ok = 1;
            return;
        }
        while (cyw_cycles() - sent_at < 864 * US)
            if (hear() && in[0] == 5 && (in[1] & 7) == 2 && in[3] == o[3]) {
                r->ok = 1, r->level = strength, r->noise = noise, r->dbm = cyw_radio_dbm(strength);
                memcpy(r->answer, in, 6);
                return;
            }
    }
}

static bool runs;
static uint32_t gain;
static int power = 0;

static int tune_to(uint32_t channel) {  // 11 to 26
    int e = cyw_radio_tune(2405 + 5 * (channel - 11));
    if (e < 0)
        return e;
    cyw_radio_power(power);
    cyw_radio_gain_narrow(gain);
    find_noise();
    return CYW_OK;
}

// After cyw_wifi_set_mhz(160) and cyw_run()
CYW_CALL(int, start, uint32_t channel, int dbm) {
#ifdef CYW_154_PSM
    cyw_psm_stop();
#endif
    int e = cyw_radio_start();
    if (e)
        return e;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0x8408 : 0);
        crc_table[i] = v;
        cosines[i] = lroundf(4096 * cosf(i * 6.2831853f / 256));
    }
    for (uint32_t s = 0; s < 8; s++) {
        signs[s] = 0;
        for (uint32_t k = 0; k < 32; k++)  // as if the symbol repeated
            signs[s] |= (uint32_t)(chip(s, k) ^ chip(s, (k + 31) & 31) ^ (k & 1)) << k;
    }
    make_wave();
    power = dbm, gain = 0;
    e = tune_to(channel);
    // the lowest gain that shows the noise: more only makes strong signals too strong
    while (!e && noise < 100 && gain < 7)
        gain++, e = tune_to(channel);
#ifdef CYW_154_PSM
    if (!e)
        e = start_psm();
#endif
    runs = !e;
    return e;
}

CYW_CALL(int, tune, uint32_t channel) {
#ifdef CYW_154_PSM
    cyw_psm_pause();
    int e = tune_to(channel);
    use_psm(psm_does);  // the zero is another one
    return e;
#else
    return tune_to(channel);
#endif
}

CYW_CALL(void, set_power, int dbm) {  // -4 to 10
    power = dbm;
    cyw_radio_power(dbm);
}

CYW_CALL(int, dbm_now) {  // what is on the channel now; the noise alone gives about -100
    uint32_t p = 0;
    for (int i = 0; i < 64; i++)
        p += look();
    return cyw_radio_dbm(p / 64);
}

// 32 samples as they are, 2 us apart: with nothing on air they are noise, for random numbers
CYW_CALL(void, noise_now, uint32_t w[32]) {
    cyw_wait_us(66);  // none of the last call
    uint32_t at = newest();
    for (int i = 0; i < 32; i++)
        w[i] = sample(at - 80 * i);
}

void cyw_loop(void) {
    if (runs)
        for (int i = 0; i < 40 && !hear();
             i++) {  // after a frame at once back to the calls that wait
        }
}
