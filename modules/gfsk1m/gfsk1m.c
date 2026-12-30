#include "gfsk1m.h"
#include <math.h>

enum {
    N = GFSK_RING,
    US = GFSK_US,
    AHEAD = 760,   // nobody waits for a sample further ahead
    LEAD_US = 18,  // to turn the transmitter on
    STEP = 20,     // samples of the ring between two of the search: two in a bit
};

int gfsk_dc_i, gfsk_dc_q;
uint32_t gfsk_noise, gfsk_strength;
static uint32_t in_block, sum_block, blocks, lowest;
static uint32_t phases;  // in a turn that a transition can end in
static uint32_t gain;
static int power;

// The search
static uint32_t cursor;  // the next sample
static bool lost;        // start again with the newest sample
static uint32_t v0, v1;  // bits from the even and odd samples
static int i1, q1, i2, q2;
static int vr, vi;  // direction of no deviation
static int bi, bq;  // the last sample of gfsk_bit()

// ---- transmitter: pieces of 1 us, from the middle of one bit to the middle of the next ----------

static float ramp(float x, int a, int b) {  // turn after the part x, 1 = a bit of ones
    return (a + b) * x / 2 + (a - b) * sinf(3.14159265f * x) / 6.2831853f;
}

static void make_wave(void) {
    static uint32_t w[40];
    for (int k = 0; k < 4; k++)
        for (uint32_t phase = 0; phase < phases; phase++) {
            for (int i = 0; i < 40; i++) {
                float p = phase + ramp(i / 40.0f, k & 1 ? 1 : -1, k & 2 ? 1 : -1);
                p *= 6.2831853f / phases;
                w[i] = cyw_radio_word(CYW_RADIO_FULL * cosf(p), CYW_RADIO_FULL * sinf(p));
            }
            cyw_radio_play_load(N + (k * phases + phase) * 40, 40, w);
        }
}

static void listen(void) {
    cyw_radio_listen();
    REG16(MAC_CAPTURE_END) = N - 1;
    cyw_wait_us(10);
    lost = true;
}

uint32_t gfsk_send(const uint8_t *bits, uint32_t n, uint32_t t) {
    uint32_t late = 0, phase = 0, before = bits[0];
    if ((int32_t)(t - cyw_cycles()) < (LEAD_US + 1) * US)
        t = cyw_cycles() + (LEAD_US + 1) * US;
    while ((int32_t)(cyw_cycles() - (t - LEAD_US * US)) < 0) {
    }
    uint32_t was = cyw_lock();
    cyw_radio_capture_stop();
    uint32_t piece = N + (before * 3 * phases + phase) * 40;
    if (cyw_radio_play_on(piece, piece + 39) == CYW_OK) {
        while ((int32_t)(cyw_cycles() - t) < 0) {
        }
        cyw_radio_play_start();
        t += US / 4;
        for (uint32_t i = 0; i < n; i++, t += US) {
            uint32_t bit = i + 1 < n ? bits[i + 1] : bits[i], k = before | bits[i] << 1;
            phase = (phase + phases + (k == 3) - (k == 0)) % phases;
            k = bits[i] | bit << 1, before = bits[i];
            uint32_t to = N + (k * phases + phase) * 40;
            int32_t d = cyw_cycles() - t;
            if (d > US / 2)
                late++;
            while (d < 0)
                d = cyw_cycles() - t;
            cyw_radio_play_next(piece + 39, to);
            piece = to;
        }
        while ((int32_t)(cyw_cycles() - t - US / 2) < 0) {
        }
        cyw_radio_play_off();
    }
    listen();
    cyw_unlock(was);
    return late;
}

// ---- noise --------------------------------------------------------------------------------------

uint32_t gfsk_look(void) {
    uint32_t at = gfsk_back(cyw_radio_newest(), 330), e = 0;
    int a = gfsk_dc_i >> 10, b = gfsk_dc_q >> 10, x = 0, y = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t w = cyw_radio_sample(at);
        int p = cyw_radio_i40(w), q = cyw_radio_q40(w);
        x += p, y += q, p -= a, q -= b;
        e += p * p + q * q;
        at += 20;
        if (at >= N)
            at -= N;
    }
    e /= 16;
    if (e < gfsk_noise * 2) {
        gfsk_dc_i += (x * 64 - gfsk_dc_i) >> 6;
        gfsk_dc_q += (y * 64 - gfsk_dc_q) >> 6;
    }
    sum_block += e < 1u << 26 ? e : 1u << 26;  // the quietest of 128 blocks of 16 looks
    if (++in_block == 16) {
        if (sum_block < lowest)
            lowest = sum_block;
        in_block = sum_block = 0;
        if (++blocks == 128) {
            gfsk_noise = lowest / 15 + 1;
            lowest = ~0u;
            blocks = 0;
        }
    }
    return e;
}

static void find_noise(void) {
    cyw_radio_listen();
    cyw_radio_zero();  // it records over the whole memory
    make_wave();
    listen();
    cyw_wait_us(420);
    gfsk_noise = 1u << 28;
    gfsk_dc_i = gfsk_dc_q = 0;
    for (int i = 0; i < 400; i++)
        gfsk_look();
    in_block = sum_block = blocks = 0;
    lowest = ~0u;
    while (gfsk_noise == 1u << 28)
        gfsk_look();
}

static int tune_to(uint32_t mhz) {
    int e = cyw_radio_tune(mhz);
    if (e < 0)
        return e;
    cyw_radio_power(power);
    cyw_radio_gain_narrow(gain);
    find_noise();
    return CYW_OK;
}

int gfsk_start(uint32_t mhz, int dbm, uint32_t deviation) {
    int e = cyw_radio_start();
    if (e)
        return e;
    phases = deviation == 250 ? 4 : 6;
    power = dbm, gain = 0;
    e = tune_to(mhz);
    while (!e && gfsk_noise < 100 && gain < 7)
        gain++, e = tune_to(mhz);
    return e;
}

int gfsk_tune(uint32_t mhz) {
    int e = cyw_radio_tune(mhz);
    if (e < 0)
        return e;
    cyw_radio_power(power);
    cyw_radio_gain_narrow(gain);
    listen();
    cyw_wait_us(30);
    int x = 0, y = 0;
    for (uint32_t k = 0, at = gfsk_back(cyw_radio_newest(), 1000); k < 64; k++) {
        uint32_t w = cyw_radio_sample(at);
        x += cyw_radio_i40(w), y += cyw_radio_q40(w);
        at = at + 15 < N ? at + 15 : at + 15 - N;
    }
    gfsk_dc_i = x * 16, gfsk_dc_q = y * 16;
    return CYW_OK;
}

// ---- receiver -----------------------------------------------------------------------------------

static inline uint32_t after(uint32_t at, uint32_t n) {
    at += n;
    return at >= N ? at - N : at;
}

// The best sampling point and the carrier offset from the last 16 bits of the sync word
static bool settle(uint32_t last, uint32_t sync) {  // last: where the last bit starts, roughly
    static int si[73], sq[73];
    int a = gfsk_dc_i >> 10, b = gfsk_dc_q >> 10, best = 0, at = 0;
    uint32_t p = gfsk_back(last, 15 * 40 + 20);
    while (gfsk_back(cyw_radio_newest(), last) < 90) {
    }
    if (gfsk_back(cyw_radio_newest(), p) > N - AHEAD)
        return false;
    for (int k = 0; k < 73; k++, p = after(p, 10)) {
        uint32_t w = cyw_radio_sample(p);
        si[k] = cyw_radio_i40(w) - a, sq[k] = cyw_radio_q40(w) - b;
    }
    for (int j = 0; j < 5; j++) {
        int s = 0;
        for (int i = 0; i < 16; i++) {
            int k = j + 4 * i, x = (sq[k + 4] * si[k] - si[k + 4] * sq[k]) >> 4;
            s += sync >> (15 - i) & 1 ? x : -x;
        }
        if (s > best)
            best = s, at = j;
    }
    int64_t r[2] = {0}, q[2] = {0};
    int n[2] = {0};
    uint32_t e = 0;
    for (int i = 0; i < 16; i++) {  // where a one and a zero turn; no deviation is between
        int bit = sync >> (15 - i) & 1, x = at + 4 * i, y = x + 4;
        r[bit] += si[y] * si[x] + sq[y] * sq[x], q[bit] += sq[y] * si[x] - si[y] * sq[x], n[bit]++;
        e += (uint32_t)(si[x] * si[x] + sq[x] * sq[x]) / 16;
    }
    gfsk_strength = e;
    vr = 256, vi = 0;
    if (n[0] && n[1]) {
        int64_t x = r[0] / n[0] + r[1] / n[1], y = q[0] / n[0] + q[1] / n[1];
        while ((x < 0 ? -x : x) + (y < 0 ? -y : y) > 400)
            x /= 2, y /= 2;
        vr = x, vi = y;
    }
    bi = si[at + 64], bq = sq[at + 64];
    cursor = after(gfsk_back(last, 15 * 40 + 20), (at + 64) * 10 + 40);
    return true;
}

// Two samples in a bit, turns over one bit. The address of the next sample is written early: the
// memory works while the CPU does
bool gfsk_find(uint32_t sync, uint32_t us) {
    if (lost || gfsk_back(cyw_radio_newest(), cursor) > N - AHEAD)
        cursor = gfsk_back(cyw_radio_newest(), 400), v0 = v1 = ~sync, i1 = q1 = i2 = q2 = 0;
    lost = false;
    int a = gfsk_dc_i >> 10, b = gfsk_dc_q >> 10;
    uint32_t p = cursor;
    for (uint32_t n = us / 4 + 1; n; n--) {
        uint32_t d;
        while (d = gfsk_back(cyw_radio_newest(), p), d > N - AHEAD || d < 9 * STEP) {
        }
        if (d > N - AHEAD - 200) {
            lost = true;
            return false;
        }
        REG32(MAC_SAMPLE_ADDR) = p * 4;
        for (int j = 0; j < 8; j++) {
            p = after(p, STEP);
            uint32_t w = REG32(MAC_SAMPLE_DATA);
            REG32(MAC_SAMPLE_ADDR) = p * 4;
            int i = cyw_radio_i40(w) - a, q = cyw_radio_q40(w) - b;
            uint32_t v = v1 << 1 | (uint32_t)(q * i2 - i * q2 > 0);
            i2 = i1, q2 = q1, i1 = i, q1 = q, v1 = v0, v0 = v;
            uint32_t x = v ^ sync;
            x &= x - 1, x &= x - 1;
            if (!x) {
                cursor = p;
                if (settle(gfsk_back(p, 3 * STEP), sync))
                    return true;
                lost = true;
                return false;
            }
        }
    }
    cursor = p;
    return false;
}

int gfsk_bit(void) {
    uint32_t d;
    while (d = gfsk_back(cyw_radio_newest(), cursor), d > N - AHEAD || d < 4) {
    }
    if (d > N - AHEAD - 200) {
        lost = true;
        return -1;
    }
    uint32_t w = cyw_radio_sample(cursor);
    int i = cyw_radio_i40(w) - (gfsk_dc_i >> 10), q = cyw_radio_q40(w) - (gfsk_dc_q >> 10);
    int c = (q * bi - i * bq) >> 9, r = (i * bi + q * bq) >> 9;
    bi = i, bq = q, i1 = i2 = q1 = q2 = 0;
    cursor = after(cursor, 40);
    return c * vr - r * vi > 0;
}

uint32_t gfsk_time(void) {
    uint32_t c = cyw_cycles(), d = gfsk_back(cyw_radio_newest(), cursor);
    return c - (d > N - AHEAD ? (int)d - N : (int)d) * (US / 40) - US;
}
