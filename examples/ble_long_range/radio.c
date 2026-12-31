// Bluetooth LE Long Range (LE Coded PHY) with the Wi-Fi radio, in the Wi-Fi CPU of the CYW43439 at
// 160 MHz.
//
// Every bit becomes two by a convolutional code. At 125 kb/s (S=8) each of these is sent as four
// symbols, 1100 or 0011, at 500 kb/s (S=2) as one. Symbols take 1 us.
// Packet: 00111100 ten times, then with S=8 the access address, 2 bits for the S of the rest and 3
// zeros, then header, length, payload, CRC-24 and 3 zeros.
//
// Receiver: 1100 turns the phase half a turn forth and back, 0011 back and forth. The difference of
// the two correlations over 4 us is one product. Its sign is compared with the coded access
// address in every us. After that the products go into a Viterbi decoder.
#include <math.h>
#include <string.h>
#include "gfsk1m.h"
#include "types.h"

enum {
    N = GFSK_RING,
    US = GFSK_US,
    AHEAD = 760,                  // nobody waits for a sample further ahead
    ERRORS = 15,                  // of the 64 bits of the coded access address
    HEADER = 16 + 10,             // bits; the decoder needs some more to be sure of the first 16
    FINE = 12,                    // coded bits for the timing and the carrier offset
    MOST = 8 * (LR_MAX + 3) + 3,  // bits after the access address
};

#define ACCESS 0x8e89bed6u  // of all advertisements

CYW_QUEUE(lr_packet_t, packets, 24);
CYW_SHARED(lr_count_t, count);

static bool runs;
static uint32_t primary = 38;
static uint32_t want[2];  // the coded access address, first and second half
static uint32_t mode[2];  // the 10 coded bits after it for S=8 and S=2

// ---- code ---------------------------------------------------------------------------------------

static inline uint32_t coded(uint32_t b, uint32_t s) {  // s: the three bits before, latest lowest
    uint32_t x = b ^ s >> 1 ^ s >> 2;
    return ((x ^ s) & 1) | (x & 1) << 1;  // the first one is bit 0
}

static int8_t cost[8][2];  // of a new state, for the first and second soft value: 1 or -1
static int16_t soft[2 * MOST];
static uint8_t from[MOST];  // for every state, which of two came before
static uint8_t decoded[MOST];

static int32_t metric[8];
static uint32_t done;  // steps

static void decode_start(void) {
    for (int i = 0; i < 8; i++)
        metric[i] = i ? -(1 << 29) : 0;
    done = 0;
}

static void decode_step(void) {
    int32_t w[8];
    int x = soft[2 * done], y = soft[2 * done + 1];
    uint32_t f = 0;
    for (uint32_t t = 0; t < 8; t++) {
        uint32_t s = t >> 1;  // or s + 4, which inverts both
        int c = cost[t][0] * x + cost[t][1] * y, a = metric[s] + c, b = metric[s + 4] - c;
        if (b > a)
            f |= 1u << t, a = b;
        w[t] = a;
    }
    for (int t = 0; t < 8; t++)
        metric[t] = w[t];
    from[done++] = f;
}

static void decode_end(bool ends) {  // ends: with three zeros
    uint32_t t = 0;
    for (uint32_t i = 1; i < 8 && !ends; i++)
        if (metric[i] > metric[t])
            t = i;
    for (uint32_t k = done; k--;) {
        decoded[k] = t & 1;
        t = t >> 1 | (from[k] >> t & 1) << 2;
    }
}

static uint32_t mhz_of(uint32_t channel) {
    return channel == 37   ? 2402
           : channel == 38 ? 2426
           : channel == 39 ? 2480
           : channel < 11  ? 2404 + 2 * channel
                           : 2406 + 2 * channel;
}

static inline uint32_t whiten(uint32_t *w) {
    uint32_t b = *w & 1;
    *w = *w >> 1 ^ (b ? 0x44 : 0);
    return b;
}

static uint32_t crc_of(const uint8_t *p, uint32_t n) {  // bit 0 is the last one on air
    uint32_t c = 0x555555;
    for (; n; n--, p++)
        for (int i = 0; i < 8; i++)
            c = (c << 1 & 0xffffff) ^ ((c >> 23 ^ *p >> i) & 1 ? 0x65b : 0);
    return c;
}

// ---- receiver -----------------------------------------------------------------------------------

static uint32_t cursor, ended;  // the next sample; the end of the access address in cycles
static bool lost;
static int cr[5], ci[5];  // turns the carrier offset back over 0 to 4 us, * 4096

static uint32_t ones(uint32_t v) {
    v -= v >> 1 & 0x55555555;
    v = (v & 0x33333333) + (v >> 2 & 0x33333333);
    return ((v + (v >> 4)) & 0x0f0f0f0f) * 0x01010101 >> 24;
}

static inline uint32_t after(uint32_t at, uint32_t n) {
    at += n;
    return at >= N ? at - N : at;
}

static bool settle(uint32_t end) {  // end: of the access address, half a us early or late

    enum { SIZE = FINE * 16 + 5 };

    static int si[SIZE], sq[SIZE];
    int a = gfsk_dc_i >> 10, b = gfsk_dc_q >> 10, at = 0;
    uint32_t p = gfsk_back(end, FINE * 160 + 20), e = 0;
    while (gfsk_back(cyw_radio_newest(), end) < 60 ||
           gfsk_back(cyw_radio_newest(), end) > N - AHEAD) {
    }
    if (gfsk_back(cyw_radio_newest(), p) > N - AHEAD)
        return false;
    for (int k = 0; k < SIZE; k++, p = after(p, 10)) {
        uint32_t w = cyw_radio_sample(p);
        si[k] = cyw_radio_i40(w) - a, sq[k] = cyw_radio_q40(w) - b;
    }
    int best = 0;
    for (int o = 0; o < 5; o++) {
        int sum = 0;
        for (int i = 4; i < FINE; i++) {
            int *x = si + o + 16 * i, *y = sq + o + 16 * i;
            int u = (x[0] + x[16]) / 2 - x[8], v = (y[0] + y[16]) / 2 - y[8];
            int m = (u * (y[4] + y[12]) - v * (x[4] + x[12])) >> 5;
            sum += want[1] >> (FINE - 1 - i) & 1 ? m : -m;
        }
        if (sum > best)
            best = sum, at = o;
    }
    if (!best)
        return false;
    int re = 0, im = 0;
    for (int i = 0; i < FINE; i++) {  // the turn in a us that the symbols do not explain
        int one = want[1] >> (FINE - 1 - i) & 1 ? 1 : -1;
        for (int j = 0; j < 4; j++) {
            int k = at + 16 * i + 4 * j, way = j < 2 ? one : -one;
            re += way * ((sq[k + 4] * si[k] - si[k + 4] * sq[k]) >> 6);
            im -= way * ((si[k + 4] * si[k] + sq[k + 4] * sq[k]) >> 6);
            e += (uint32_t)(si[k] * si[k] + sq[k] * sq[k]) >> 6;
        }
    }
    gfsk_strength = e / (4 * FINE) * 64;
    float x = re, y = im, r = sqrtf(x * x + y * y);
    int c = 4096 * x / r, d = 4096 * y / r;
    cr[0] = 4096, ci[0] = 0;
    for (int k = 1; k < 5; k++)
        cr[k] = (cr[k - 1] * c - ci[k - 1] * d) >> 12,
        ci[k] = (cr[k - 1] * d + ci[k - 1] * c) >> 12;
    cursor = after(gfsk_back(end, 20), at * 10);
    ended = cyw_cycles() - gfsk_back(cyw_radio_newest(), cursor) * (US / 40);
    return true;
}

static inline uint32_t both(uint32_t w, uint32_t zero) {  // q above, i below: one addition for both
    return ((uint32_t)((int32_t)(w << 6) >> 3) & 0xffff0000) + cyw_radio_i40(w) - zero;
}

// Takes about 100 of the 160 cycles in a us, most of them for memory. Looking twice in a us would
// find weaker packets, but is too slow
static bool find(uint32_t us) {
    static uint32_t h[8], seen[32][4], block;  // seen: signs of 32 products, 4 us apart
    if (lost || gfsk_back(cyw_radio_newest(), cursor) > N - AHEAD) {
        cursor = gfsk_back(cyw_radio_newest(), 380);
        memset(seen, 0, sizeof seen);
    }
    lost = false;
    const uint32_t zero = (uint32_t)(gfsk_dc_q >> 10 << 16) + (gfsk_dc_i >> 10);
    uint32_t p = cursor;
    for (uint32_t n = us / 4 + 1; n; n--) {
        uint32_t d;
        while (d = gfsk_back(cyw_radio_newest(), p), d > N - AHEAD || d < 5 * 40) {
        }
        if (d > N - AHEAD - 200) {
            count.behind++;
            lost = true;
            return false;
        }
        uint32_t *old = seen[block & 31], *now = seen[++block & 31];
        REG32(MAC_SAMPLE_ADDR) = p * 4;
        for (int j = 0; j < 4; j++) {
            h[j] = h[j + 4];
            p = after(p, 40);
            uint32_t w = REG32(MAC_SAMPLE_DATA);
            REG32(MAC_SAMPLE_ADDR) = p * 4;
            h[j + 4] = both(w, zero);
        }
        for (int j = 0; j < 4; j++) {
            int32_t a = h[j + 1] - h[j + 3], b = h[j + 2] + h[j + 4];
            int m = (int16_t)a * (b >> 16) - (a >> 16) * (int16_t)b;
            uint32_t high = now[j], low = old[j] << 1 | (uint32_t)-m >> 31;
            now[j] = low;  // it had the bits from 128 us ago
            uint32_t bad = ones(low ^ want[1]);
            if (bad <= 11 && bad + ones(high ^ want[0]) <= ERRORS) {
                if (settle(gfsk_back(p, (3 - j) * 40)))
                    return true;
                lost = true;
                return false;
            }
        }
    }
    cursor = p;
    return false;
}

// The CPU is too slow to do everything in time, so samples go into memory first, one in a us
static uint32_t raw[1 + 4 * 10 + 8 * MOST];
static uint32_t got;
static int skew, slip;  // of the clock of the sender in a us, summed up; 1 << 20 is a sample

static bool fetch(uint32_t until) {  // takes what there is
    uint32_t d = gfsk_back(cyw_radio_newest(), cursor), p = cursor, n = d / 40;
    const uint32_t zero = (uint32_t)(gfsk_dc_q >> 10 << 16) + (gfsk_dc_i >> 10);
    if (got >= until || d > N - AHEAD)
        return true;
    if (d > N - AHEAD - 200) {
        count.behind++;
        return false;
    }
    if (n > until - got)
        n = until - got;
    REG32(MAC_SAMPLE_ADDR) = p * 4;
    for (uint32_t *to = raw + got, *end = to + n; to < end;) {
        p = after(p, 40);
        uint32_t w = REG32(MAC_SAMPLE_DATA);
        REG32(MAC_SAMPLE_ADDR) = p * 4;
        *to++ = both(w, zero);
    }
    slip += skew * (int)n;
    if (slip >= 1 << 20)
        p = gfsk_back(p, 1), slip -= 1 << 20;
    else if (slip <= -(1 << 20))
        p = after(p, 1), slip += 1 << 20;
    cursor = p, got += n;
    return true;
}

static int soft_of(const uint32_t *w, uint32_t s, uint32_t shift) {  // of the coded bit at w[0]
    int m, i = (int16_t)w[0], q = (int32_t)w[0] >> 16;
    if (s == 2) {
        int u = (int16_t)w[1], v = (int32_t)w[1] >> 16;
        m = ((v * i - u * q) >> 6) * (cr[1] >> 6) - ((u * i + v * q) >> 6) * (ci[1] >> 6);
    } else {
        int x[5], y[5];
        for (int k = 1; k < 5; k++) {
            int u = (int16_t)w[k], v = (int32_t)w[k] >> 16;
            x[k] = (u * cr[k] + v * ci[k]) >> 12, y[k] = (v * cr[k] - u * ci[k]) >> 12;
        }
        m = ((i + x[4]) / 2 - x[2]) * (y[1] + y[3]) - ((q + y[4]) / 2 - y[2]) * (x[1] + x[3]);
    }
    m >>= shift;
    return m > 8191 ? 8191 : m < -8191 ? -8191 : m;
}

static bool receive(uint32_t channel, lr_packet_t *h) {
    lost = true;
    h->ms = cyw_time_ms(), h->dbm = cyw_radio_dbm(gfsk_strength), h->channel = channel;
    // One crystal makes its carrier and its symbols, so the carrier offset tells how fast it is:
    // 1 kHz of 2.4 GHz is 40 samples / 2.4e6 in a us. The angle is about ci / cr
    slip = 0, skew = 2782 * ci[1] / 4096;
    uint32_t shift = 0;
    while (4 * (uint64_t)gfsk_strength >> shift > 4096)
        shift++;
    for (got = 0; got < 41;)
        if (!fetch(41))
            return false;
    int sum[2] = {0}, all = 0;
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 10; i++) {
            int m = soft_of(raw + 4 * i, 8, shift);
            sum[k] += mode[k] >> i & 1 ? m : -m, all += m < 0 ? -m : m;
        }
    h->s = sum[1] > sum[0] ? 2 : 8;
    if (sum[h->s == 2] < all / 2 * 6 / 10)  // noise, that is not worth decoding
        return false;
    count.synced++;
    uint32_t white = channel | 0x40, length = 0, total = 0, each = h->s == 2 ? 1 : 4;
    decode_start();
    while (!total || done < total) {
        if (!fetch(41 + 2 * each * (total ? total : MOST)))
            return false;
        uint32_t at = 40 + 2 * each * done;
        if (got <= at + 2 * each)
            continue;
        soft[2 * done] = soft_of(raw + at, h->s, shift);
        soft[2 * done + 1] = soft_of(raw + at + each, h->s, shift);
        decode_step();
        if (!total && done == HEADER) {
            decode_end(false);
            for (int i = 0; i < 16; i++)
                length |= (decoded[i] ^ whiten(&white)) << i;
            // The types in extended advertising: requests, answers and the advertisements
            if (!(1 << (length & 15) & (1 << 3 | 1 << 5 | 1 << 7 | 1 << 8)))
                return false;
            length = 2 + (length >> 8), total = 8 * (length + 3) + 3;
        }
    }
    decode_end(true);
    h->khz = atan2f(ci[1], cr[1]) * 159.155f;
    memset(h->pdu, 0, sizeof h->pdu);
    white = channel | 0x40;
    for (uint32_t i = 0; i < 8 * length; i++)
        h->pdu[i >> 3] |= (decoded[i] ^ whiten(&white)) << (i & 7);
    uint32_t crc = 0;
    for (uint32_t i = 0; i < 24; i++)
        crc = crc << 1 | (decoded[8 * length + i] ^ whiten(&white));
    h->length = length;
    if (crc != crc_of(h->pdu, length)) {
        count.bad++;
        return false;
    }
    count.good++;
    return true;
}

// Where and when the rest of an advertisement comes, 0 = nowhere
static uint32_t pointer(const lr_packet_t *h, uint32_t *channel) {
    const uint8_t *p = h->pdu;
    if ((p[0] & 15) != 7 || h->length < 4 || !(p[2] & 63) || !(p[3] & 16))
        return 0;
    p += 4 + (p[3] & 1 ? 6 : 0) + (p[3] & 2 ? 6 : 0) + (p[3] & 4 ? 1 : 0) + (p[3] & 8 ? 2 : 0);
    if (p + 3 > h->pdu + h->length)
        return 0;
    uint32_t v = p[0] | p[1] << 8 | p[2] << 16;
    *channel = v & 63;
    return *channel < 37 && v >> 21 == 2 ? (v >> 8 & 0x1fff) * (v & 128 ? 300 : 30) : 0;
}

// ---- transmitter --------------------------------------------------------------------------------

enum { HEAD = 80 + 8 * 37 };  // preamble, access address, S and 3 zeros

static uint8_t long_bits[HEAD + 8 * MOST], short_bits[HEAD + 16 * (8 * (9 + 3) + 3)];
static uint8_t *bits;
static uint32_t nbits, state;

static void put(uint32_t b, uint32_t s) {
    uint32_t c = coded(b, state);
    state = (state << 1 & 7) | b;
    for (int k = 0; k < 2; k++, c >>= 1)
        for (uint32_t i = 0; i < s / 2; i++)
            bits[nbits++] = s == 2 ? c & 1 : (c & 1) ^ (i > 1);
}

static void make(uint8_t *to, const uint8_t *pdu, uint32_t length, uint32_t channel, uint32_t s) {
    uint32_t white = channel | 0x40, crc = crc_of(pdu, length);
    bits = to, nbits = state = 0;
    for (int i = 0; i < 80; i++)
        bits[nbits++] = 0x3c >> (i & 7) & 1;
    for (int i = 0; i < 32; i++)
        put(ACCESS >> i & 1, 8);
    put(s == 2, 8);
    for (int i = 0; i < 4; i++)
        put(0, 8);
    for (uint32_t i = 0; i < 8 * length; i++)
        put((pdu[i >> 3] >> (i & 7) & 1) ^ whiten(&white), s);
    for (int i = 23; i >= 0; i--)
        put((crc >> i & 1) ^ whiten(&white), s);
    for (int i = 0; i < 3; i++)
        put(0, s);
}

static int go_back(int i, int q) {  // to the primary channel, with its zero of the receiver
    int e = gfsk_tune(mhz_of(primary));
    gfsk_dc_i = i, gfsk_dc_q = q;
    lost = true;
    return e;
}

CYW_CALL(int, send, uint32_t channel, uint32_t s, uint32_t length, const uint8_t pdu[LR_MAX]) {
    if (channel > 39 || length < 2 || length > LR_MAX || (s != 2 && s != 8))
        return CYW_E_RANGE;
    int i = gfsk_dc_i, q = gfsk_dc_q, e = gfsk_tune(mhz_of(channel));
    make(long_bits, pdu, length, channel, s);
    if (!e)
        count.late += gfsk_send(bits, nbits, cyw_cycles()), count.sent++;
    int f = go_back(i, q);
    return e ? e : f;
}

// An extended advertisement: pointers on 37, 38 and 39, then the data on another channel
CYW_CALL(int, advertise, const lr_advertisement_t *a) {
    enum { GAP = 500 };  // us, to change the channel

    static uint8_t id;
    const uint32_t channel = a->channel, s = a->s, length = a->length;
    if (channel > 36 || length > LR_DATA || (s != 2 && s != 8))
        return CYW_E_RANGE;
    const int i = gfsk_dc_i, q = gfsk_dc_q;
    id++;
    static uint8_t pdu[LR_MAX];
    const uint8_t head[4] = {0x47, 9 + 1 + length, 9,
                             0x09};  // random address; 9 bytes, address + id
    memcpy(pdu, head, 4);
    for (int k = 0; k < 6; k++)
        pdu[4 + k] = a->address[5 - k];
    pdu[10] = id, pdu[11] = 0x10;  // set 1
    memcpy(pdu + 12, a->data, length);
    make(long_bits, pdu, 12 + length, channel, s);
    const uint32_t n = nbits;
    uint32_t step = HEAD + s * (8 * (9 + 3) + 3) + GAP;
    step += 30 - step % 30;  // the pointer counts in 30 us
    uint32_t at = cyw_cycles() + GAP * US;
    int e = CYW_OK;
    for (uint32_t k = 0; k < 3 && !e; k++, at += step * US) {
        uint32_t away = (3 - k) * step / 30;
        const uint8_t to[9] = {0x07, 7, 6, 0x18, id, 0x10, channel, away, 2 << 5 | away >> 8};
        e = gfsk_tune(mhz_of(37 + k));
        make(short_bits, to, sizeof to, 37 + k, s);
        if (!e)
            count.late += gfsk_send(bits, nbits, at);
    }
    if (!e)
        e = gfsk_tune(mhz_of(channel));
    if (!e)
        count.late += gfsk_send(long_bits, n, at), count.sent++;
    int f = go_back(i, q);
    return e ? e : f;
}

CYW_CALL(int, start, uint32_t channel, int dbm) {  // advertisements start on 37, 38 and 39
    runs = false, lost = true;
    if (channel > 39)
        return CYW_E_RANGE;
    primary = channel;
    for (uint32_t t = 0; t < 8; t++) {
        uint32_t c = coded(t & 1, t >> 1);
        cost[t][0] = c & 1 ? 1 : -1, cost[t][1] = c & 2 ? 1 : -1;
    }
    for (uint32_t i = 0, s = 0; i < 32; i++) {
        uint32_t b = ACCESS >> i & 1, c = coded(b, s);
        s = (s << 1 & 7) | b;
        want[i / 16] = want[i / 16] << 2 | (c & 1) << 1 | c >> 1;
    }
    for (uint32_t k = 0; k < 2; k++)
        for (uint32_t i = 0, s = ACCESS >> 31 | (ACCESS >> 30 & 1) << 1 | (ACCESS >> 29 & 1) << 2;
             i < 5; i++) {
            uint32_t b = !i && k;
            mode[k] = (i ? mode[k] : 0) | coded(b, s) << 2 * i;
            s = (s << 1 & 7) | b;
        }
    int e = gfsk_start(mhz_of(primary), dbm, 250);
    runs = !e;
    return e;
}

enum { FOLLOW_MS = 200 };  // for all parts of an advertisement

void cyw_loop(void) {
    static lr_packet_t h;
    if (!runs)
        return;
    gfsk_look();
    if (!find(2000) || !receive(primary, &h))
        return;
    uint32_t channel, us;
    const int i = gfsk_dc_i, q = gfsk_dc_q;
    // A sender can point 2.4 s ahead, again and again; calls of the Pico wait meanwhile
    const uint32_t start = ended;
    while ((us = pointer(&h, &channel)) && ended - start + us * US < FOLLOW_MS * 1000 * US) {
        uint32_t until = ended + (us + 30 + 300) * US;  // the end of its access address, and more
        cyw_push(packets, &h);
        count.followed++;
        bool got = false;
        lost = true;
        gfsk_tune(mhz_of(channel));
        while (!got && (int32_t)(until - cyw_cycles()) > 0)
            got = find(40) && receive(channel, &h);
        if (!got) {
            go_back(i, q);
            return;
        }
        count.caught++;
    }
    cyw_push(packets, &h);
    if (h.channel != primary)
        go_back(i, q);
}
