// The protocol of the nRF24L01+ (Enhanced ShockBurst) with the Wi-Fi radio, in the Wi-Fi CPU of the
// CYW43439 at 160 MHz.
//
// Packet: preamble 8 bits, address 3 to 5 bytes, length 6 bits, packet number 2, no-acknowledgement
// flag 1, payload 0 to 32 bytes, CRC-16. The top bit goes first; a one is above the carrier.
//
// Receiver: a look at the signal level every few us. If it is loud, the address is searched with
// two samples in a bit, then the best sampling point is found, then the bits are read. The CPU is
// slower than the signal at times; the ring of samples makes up for it. Transmitter: a packet is
// put together from pieces of 1 us, see cyw_radio_play_next().
#include <math.h>
#include <string.h>
#include "cyw_radio.h"
#include "types.h"

enum {
    N = 6144,      // samples in the ring at 40 MS/s; the rest of the memory keeps the waveforms
    US = 160,      // cycles
    AHEAD = 760,   // nobody waits for a sample further ahead
    LEAD_US = 18,  // to turn the transmitter on
    LOUD = 3,      // so many times the noise is a signal
    MOST = 8 + 40 + 9 + 256 + 16,  // bits
};

CYW_QUEUE(nrf24_packet_t, packets, 32);
CYW_SHARED(nrf24_count_t, count);
CYW_SHARED(uint8_t, address[12]);  // pipe 0, pipe 1; the last byte on air is address[0], as in RF24
CYW_SHARED(uint8_t, others[4]);    // the low bytes of pipes 2 to 5
CYW_SHARED(uint32_t, pipes) = 0;   // bit mask of open pipes
CYW_SHARED(uint32_t, width) = 5;   // of an address
CYW_SHARED(uint32_t, fixed) = 0;   // payload length without dynamic length, 0 = dynamic
CYW_SHARED(uint32_t, answers) = 1;     // acknowledge
CYW_SHARED(uint32_t, ack_us) = 140;    // from the end of a packet to its acknowledgement
CYW_SHARED(uint8_t, ack_payload[36]);  // length, data: goes with every acknowledgement

static uint32_t rate;    // 0 = 1M, 1 = 2M, 2 = 250k, as in RF24
static uint32_t stride;  // samples of the ring per kept sample
static uint32_t per;     // kept samples in a bit
static bool runs;

// ---- transmitter: pieces of 1 us, from the middle of one bit to the middle of the next
// ----------- The deviation is 167 kHz (333 at 2 Mb/s): a sixth of a turn in a bit, so six phases
// are enough

static uint16_t piece[4 * MOST + 8];
static uint32_t pieces;

static float ramp(float x, int a, int b) {  // phase in sixths of a turn after the part x
    return (a + b) * x / 2 + (a - b) * sinf(3.14159265f * x) / 6.2831853f;
}

static void make_wave(void) {
    static uint32_t w[40];
    int kinds = rate == 1 ? 8 : 4;
    for (int k = 0; k < kinds; k++)
        for (int phase = 0; phase < 6; phase++) {
            int a = k & 1 ? 1 : -1, b = k & 2 ? 1 : -1, c = k & 4 ? 1 : -1;
            for (int i = 0; i < 40; i++) {
                float x = i / 40.0f, p = phase;
                if (rate != 1)
                    p += ramp(x, a, b);
                else if (i < 20)
                    p += ramp(2 * x, a, b);
                else
                    p += (a + b) / 2 + ramp(2 * x - 1, b, c);
                p *= 6.2831853f / 6;
                w[i] = cyw_radio_word(CYW_RADIO_FULL * cosf(p), CYW_RADIO_FULL * sinf(p));
            }
            cyw_radio_play_load(N + (k * 6 + phase) * 40, 40, w);
        }
}

static uint8_t bits[1 + MOST + 2];  // half a bit more in front, up to two behind
static uint32_t nbits;

static void put(uint32_t v, int n) {
    while (n--)
        bits[nbits++] = v >> n & 1;
}

static void make_packet(const uint8_t *to, uint32_t pid, bool noack, const uint8_t *data,
                        uint32_t length) {
    nbits = 1;
    put(to[width - 1] & 0x80 ? 0xaa : 0x55, 8);
    bits[0] = bits[1];  // half a bit more in front
    uint32_t from = nbits;
    for (int i = width - 1; i >= 0; i--)
        put(to[i], 8);
    put(fixed ? 0 : length, 6);
    put(pid, 2);
    put(noack, 1);
    for (uint32_t i = 0; i < length; i++)
        put(data[i], 8);
    uint32_t crc = 0xffff;
    for (uint32_t i = from; i < nbits; i++)
        crc = (crc << 1 & 0xffff) ^ ((crc >> 15 ^ bits[i]) & 1 ? 0x1021 : 0);
    put(crc, 16);
    bits[nbits] = bits[nbits - 1];
    if (!(nbits & 1))  // 2 Mb/s takes two at a time
        bits[nbits + 1] = bits[nbits];
    int phase = 0;
    pieces = 0;
    if (rate == 1) {
        for (uint32_t i = 0; i < nbits; i += 2) {
            uint32_t k =
                bits[i] | bits[i + 1] << 1 | (i + 2 <= nbits ? bits[i + 2] : bits[i + 1]) << 2;
            piece[pieces++] = N + (k * 6 + phase) * 40;
            int a = k & 1 ? 1 : -1, b = k & 2 ? 1 : -1, c = k & 4 ? 1 : -1;
            phase = (phase + 6 + (a + b) / 2 + (b + c) / 2) % 6;
        }
    } else {
        uint32_t times = rate == 2 ? 4 : 1;
        for (uint32_t i = 0; i < nbits * times; i++) {
            uint32_t k = bits[i / times] | bits[(i + 1) / times] << 1;
            piece[pieces++] = N + (k * 6 + phase) * 40;
            phase = (phase + 6 + (k == 3) - (k == 0)) % 6;
        }
    }
}

static uint32_t sent_at;  // cycles at the end of the last packet sent

static void listen(void) {
    cyw_radio_listen();
    REG16(MAC_CAPTURE_END) = N - 1;
    cyw_wait_us(10);
}

static void transmit(uint32_t t) {  // on air at t, or as soon as it can
    if ((int32_t)(t - cyw_cycles()) < (LEAD_US + 1) * US)
        t = cyw_cycles() + (LEAD_US + 1) * US;
    while ((int32_t)(cyw_cycles() - (t - LEAD_US * US)) < 0) {
    }
    uint32_t was = cyw_lock();
    sent_at = t + pieces * US;
    cyw_radio_capture_stop();
    if (cyw_radio_play_on(piece[0], piece[0] + 39) == CYW_OK) {
        while ((int32_t)(cyw_cycles() - t) < 0) {
        }
        cyw_radio_play_start();
        t += US / 4;
        for (uint32_t i = 0; i + 1 < pieces; i++, t += US) {
            int32_t d = cyw_cycles() - t;
            if (d > US / 2)
                count.late++;
            while (d < 0)
                d = cyw_cycles() - t;
            cyw_radio_play_next(piece[i] + 39, piece[i + 1]);
        }
        while ((int32_t)(cyw_cycles() - t - US / 2) < 0) {
        }
        cyw_radio_play_off();
    }
    count.sent++;
    listen();
    cyw_unlock(was);
}

// ---- noise, as in modules/ieee802154
// -------------------------------------------------------------

#define I      cyw_radio_i40
#define Q      cyw_radio_q40
#define newest cyw_radio_newest

static int dc_i, dc_q;  // the zero of the receiver, * 1024
static uint32_t noise;
static uint32_t in_block, sum_block, blocks, lowest;

static inline uint32_t back(uint32_t at, uint32_t n) {  // n samples before `at`
    return at >= n ? at - n : at + N - n;
}

static uint32_t look(void) {  // power over the last 8 us
    uint32_t at = back(newest(), 330), e = 0;
    int a = dc_i >> 10, b = dc_q >> 10, x = 0, y = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t w = cyw_radio_sample(at);
        int p = I(w), q = Q(w);
        x += p, y += q, p -= a, q -= b;
        e += p * p + q * q;
        at += 20;
        if (at >= N)
            at -= N;
    }
    e /= 16;
    if (e < noise * 2) {
        dc_i += (x * 64 - dc_i) >> 6;
        dc_q += (y * 64 - dc_q) >> 6;
    }
    sum_block += e < 1u << 26 ? e : 1u << 26;  // the quietest of 128 blocks of 16 looks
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

static void find_noise(void) {
    cyw_radio_listen();
    cyw_radio_zero();  // it records over the whole memory
    make_wave();
    listen();
    cyw_wait_us(420);
    noise = 1u << 28;
    dc_i = dc_q = 0;
    for (int i = 0; i < 400; i++)
        look();
    in_block = sum_block = blocks = 0;
    lowest = ~0u;
    while (noise == 1u << 28)
        look();
}

// ---- receiver
// ------------------------------------------------------------------------------------

enum { ROOM = 8 * (MOST + 80) };

static int16_t si[ROOM], sq[ROOM];
static uint32_t kept, next;  // samples kept, place of the next in the ring

static bool fetch(uint32_t until, uint32_t step) {  // keeps samples until there are so many
    int a = dc_i >> 10, b = dc_q >> 10;
    if (until > ROOM)
        return false;
    while (kept < until) {
        uint32_t n = until - kept < 8 ? until - kept : 8, need = n * step + 4, d;
        while (d = back(newest(), next), d > N - AHEAD || d < need) {
        }
        if (d > N - AHEAD - 200) {
            count.behind++;
            return false;
        }
        REG32(MAC_SAMPLE_ADDR) = next * 4;
        for (; n; n--, kept++) {
            next += step;
            if (next >= N)
                next -= N;
            uint32_t w = REG32(MAC_SAMPLE_DATA);
            REG32(MAC_SAMPLE_ADDR) = next * 4;
            si[kept] = I(w) - a, sq[kept] = Q(w) - b;
        }
    }
    return true;
}

static uint32_t ones(uint32_t v) {
    v -= v >> 1 & 0x55555555;
    v = (v & 0x33333333) + (v >> 2 & 0x33333333);
    return ((v + (v >> 4)) & 0x0f0f0f0f) * 0x01010101 >> 24;
}

static uint32_t sync_of(const uint8_t *a) {  // the first bytes on air, all but the last one
    uint32_t v = 0;
    for (int i = width - 1; i > 0; i--)
        v = v << 8 | a[i];
    return v;
}

static uint32_t resume;
static bool may_resume;
static int vr, vi;          // direction of no deviation
static uint32_t frame_end;  // cycles
static uint32_t strength;

// The turn from sample k over one bit; at 250 kb/s over 1 us, as a whole bit is more than a turn
static inline int cross(uint32_t k) {
    if (rate != 2)
        return (sq[k + 4] * si[k] - si[k + 4] * sq[k]) >> 4;
    int v = 0;
    for (uint32_t i = k; i < k + 3; i++)
        v += (sq[i + 1] * si[i] - si[i + 1] * sq[i]) >> 6;
    return v;
}

static uint32_t place;                      // of the last sample read by read_on()
static int16_t di[4 * MOST], dq[4 * MOST];  // the samples of the data: 1 for a bit, 4 at 250 kb/s
static uint16_t crc_table[256];
static int fine;  // shift, so that everything fits into 32 bits

__attribute__((noinline)) static uint32_t read_on(uint32_t have, uint32_t want, uint32_t step) {
    uint32_t d = back(newest(), place), p = place;
    if (d > N - AHEAD)
        return have;
    uint32_t n = d / step;
    if (n > want - have)
        n = want - have;
    if (!n)
        return have;
    int a = dc_i >> 10, b = dc_q >> 10;
    p += step;
    if (p >= N)
        p -= N;
    REG32(MAC_SAMPLE_ADDR) = p * 4;
    for (uint32_t k = have; k < have + n; k++) {
        place = p;
        p += step;
        if (p >= N)
            p -= N;
        uint32_t w = REG32(MAC_SAMPLE_DATA);
        REG32(MAC_SAMPLE_ADDR) = p * 4;
        di[k] = I(w) - a, dq[k] = Q(w) - b;
    }
    return have + n;
}

static inline int turn_at(uint32_t k) {
    int i = di[k + 1], q = dq[k + 1], u = di[k], w = dq[k];
    return ((q * u - i * w) >> fine) * vr - ((i * u + q * w) >> fine) * vi;
}

// Two samples in a bit from the ring, turns over one bit, compared with two addresses as they come.
// The address of the next sample is written early: the memory works while the CPU does. Returns the
// sample where the last bit starts, -1 = nothing, -2 = too slow
__attribute__((noinline)) static int search(uint32_t limit, uint32_t step, uint32_t s0, uint32_t s1,
                                            uint32_t mask, uint32_t from, uint32_t *which) {
    int a = dc_i >> 10, b = dc_q >> 10, i1 = 0, q1 = 0, i2 = 0, q2 = 0;
    uint32_t v0 = 0, v1 = 0, p = next;
    limit = (limit + 9) & ~7;
    for (uint32_t k = 0; k < limit; k += 8) {
        uint32_t d;
        while (d = back(newest(), p), d > N - AHEAD || d < 9 * step) {
        }
        if (d > N - AHEAD - 200) {
            count.behind++;
            return -2;
        }
        REG32(MAC_SAMPLE_ADDR) = p * 4;
        for (uint32_t j = k; j < k + 8; j++) {
            p += step;
            if (p >= N)
                p -= N;
            uint32_t w = REG32(MAC_SAMPLE_DATA);
            REG32(MAC_SAMPLE_ADDR) = p * 4;
            int i = I(w) - a, q = Q(w) - b;
            uint32_t v = v1 << 1 | (uint32_t)(q * i2 - i * q2 > 0);
            i2 = i1, q2 = q1, i1 = i, q1 = q, v1 = v0, v0 = v;
            uint32_t x = (v ^ s0) & mask, y = (v ^ s1) & mask;
            x &= x - 1, y &= y - 1;
            x &= x - 1, y &= y - 1;
            if ((!x || !y) && j >= from + 2) {
                *which = x != 0;
                next = p;
                return j - 2;
            }
        }
    }
    next = p;
    return -1;
}

enum { NO_PIPE = 255 };

// The last byte of an address decides. Pipes 1 to 5 share the others, and pipe 0 may have them too
static uint32_t pipe_of(uint32_t w, uint32_t which, const uint8_t *first, const uint8_t *second) {
    w &= 255;
    if (first == second)  // waiting for an acknowledgement
        return w == first[0] ? 0 : NO_PIPE;
    if (!which && w == first[0])
        return 0;
    if (!second || (!which && sync_of(first) != sync_of(second)))
        return NO_PIPE;
    if (pipes & 2 && w == second[0])
        return 1;
    for (int i = 0; i < 4; i++)
        if (pipes >> (i + 2) & 1 && w == others[i])
            return i + 2;
    return NO_PIPE;
}

// A packet to one of the addresses, that starts a little after sample `at` of the ring
static bool frame(uint32_t at, const uint8_t *first, const uint8_t *second, nrf24_packet_t *h) {
    const uint32_t whole = 8 * (width - 1), mask = whole == 32 ? ~0u : (1u << whole) - 1;
    const uint32_t s0 = first ? sync_of(first) : 0, s1 = second ? sync_of(second) : 0;
    const uint32_t few = rate == 2 ? 4 : 2, limit = (8 + whole + (rate == 1 ? 80 : 40)) * few,
                   step = rate == 2 ? stride : stride * 2;
    uint32_t v[4] = {0}, which = 0, k;
    kept = 0, next = at;
    vr = 256, vi = 0;
    int found = -1;
    if (few == 2)
        found =
            search(limit, step, first ? s0 : s1, second ? s1 : s0, mask, (whole - 1) * 2, &which);
    if (found == -2)
        return false;
    if (few == 2 && !first)
        which = 1;
    for (k = 0; few == 4 && k < limit && found < 0;
         k++) {  // coarse: 2 samples in a bit, 4 at 250 kb/s
        if (k + 4 >= kept && !fetch(kept + 8, step))
            return false;
        uint32_t p = k & (few - 1);
        int x = 0;
        for (uint32_t i = k; i < k + 3; i++)
            x += (sq[i + 1] * si[i] - si[i + 1] * sq[i]) >> 2;
        v[p] = v[p] << 1 | (x > 0);
        if (k < (whole - 1) * few)
            continue;
        if (first && ones((v[p] ^ s0) & mask) <= 2)
            found = k, which = 0;
        else if (second && ones((v[p] ^ s1) & mask) <= 2)
            found = k, which = 1;
    }
    if (found < 0) {  // the next search starts with the last bits of this one
        resume = back(next, ((whole + 2) * few + 8) * step), may_resume = true;
        return false;
    }
    count.synced++;
    const uint32_t word = which ? s1 : s0, syncs = 16, sync = word & 0xffff;
    uint32_t start = 0, at0;
    if (rate ==
        2) {  // the best sampling point is among the samples there are, first the last 16 bits
        start = found - 15 * few;
        if (!fetch(found + 12, step))
            return false;
    } else {  // it needs 4 samples in a bit
        at = (at + (found - 15 * few) * step + N - 2 * stride) % N;
        kept = 0, next = at;
        if (!fetch(syncs * per + 9, stride))
            return false;
    }
    at0 = start;
    if (rate != 2 && back(newest(), at) > N - 1000) {
        count.behind++;
        return false;
    }
    int best_s = 0;
    for (uint32_t j = start; j < start + 5; j++) {  // the best sampling point
        int s = 0;
        for (uint32_t i = 0; i < syncs; i++) {
            int x = cross(j + i * per);
            s += sync >> (syncs - 1 - i) & 1 ? x : -x;
        }
        if (s > best_s)
            best_s = s, at0 = j;
    }
    int64_t r[2] = {0}, q[2] = {0};
    int n[2] = {0};
    uint32_t e = 0;
    for (uint32_t i = 0; i < syncs; i++) {  // where a one and a zero turn; no deviation is between
        int b = sync >> (syncs - 1 - i) & 1, lag = rate == 2 ? 1 : 4;
        uint32_t x = at0 + i * per + (rate == 2 ? 1 : 0), y = x + lag;
        r[b] += si[y] * si[x] + sq[y] * sq[x], q[b] += sq[y] * si[x] - si[y] * sq[x], n[b]++;
        e += (uint32_t)(si[x] * si[x] + sq[x] * sq[x]) / syncs;
    }
    strength = e;
    if (n[0] && n[1]) {
        int64_t x = r[0] / n[0] + r[1] / n[1], y = q[0] / n[0] + q[1] / n[1];
        while ((x < 0 ? -x : x) + (y < 0 ? -y : y) > 400)
            x /= 2, y /= 2;
        vr = x, vi = y;
    }
    uint32_t crc = 0xffff, w = 0, p = at0 + syncs * per;
    for (uint32_t i = 0; i < whole; i++)
        crc = (crc << 1 & 0xffff) ^ ((crc >> 15 ^ word >> (whole - 1 - i)) & 1 ? 0x1021 : 0);
    fine = 0;
    while (e >> fine >> 18)
        fine++;
    // Reading goes first, else the samples are overwritten; the bits are done in the time left
    const uint32_t first_one = p - (rate == 2 ? 1 : 0), of_bit = rate == 2 ? 4 : 1;
    const uint32_t data_step = rate == 2 ? stride : 4 * stride;
    uint32_t length = 0, total = 17, have = 1, done = 0;
    int before = 0, now = 0;
    place = (at + first_one * stride) % N;
    di[0] = si[first_one], dq[0] = sq[first_one];
    if (rate == 1)
        di[1] = di[0], dq[1] = dq[0], di[0] = si[p - 4], dq[0] = sq[p - 4], before = turn_at(0),
        di[0] = di[1], dq[0] = dq[1];
    memset(h, 0, sizeof *h);
    while (done < total) {
        uint32_t want = total * of_bit + 1 + (rate == 1);
        if (have < want)
            have = read_on(have, want, data_step);
        uint32_t most = done + 8;
        for (; done < total && done < most; done++) {
            int v;
            if (rate == 2) {
                uint32_t k = 4 * done + 1;
                if (k + 3 >= have)
                    break;
                v = (turn_at(k) >> 2) + (turn_at(k + 1) >> 2) + (turn_at(k + 2) >> 2);
            } else if (rate == 1) {
                // The narrow filter mixes a bit with its neighbours. Weights from a fit to recorded
                // packets, they made the margin four times larger
                if (done + 2 >= have)
                    break;
                if (!done)
                    now = turn_at(0) >> 3;
                int after = turn_at(done + 1) >> 3;
                v = 6 * now - 2 * (done ? before : before >> 3) - after;
                before = now, now = after;
            } else {
                if (done + 1 >= have)
                    break;
                v = turn_at(done);
            }
            uint32_t b = v > 0;
            w = w << 1 | b;
            if (done > 16) {
                if ((done & 7) == 0) {
                    crc = (crc << 8 & 0xffff) ^ crc_table[(crc >> 8 ^ w) & 255];
                    if (done < 17 + 8 * length)
                        h->data[(done - 17) >> 3] = w;
                }
                continue;
            }
            crc = (crc << 1 & 0xffff) ^ ((crc >> 15 ^ b) & 1 ? 0x1021 : 0);
            if (done == 7) {
                h->pipe = pipe_of(w, which, first, second);
                if (h->pipe == NO_PIPE)
                    return false;
            } else if (done == 16) {
                length = w >> 3 & 63, h->pid = w >> 1 & 3, h->noack = w & 1;
                if (fixed)  // then an acknowledgement has no payload and its length field means
                            // nothing
                    length = first != second ? fixed : 0;
                if (length > 32)
                    return false;
                total = 17 + 8 * length + 16;
            }
        }
    }
    h->length = length;
    uint32_t c = cyw_cycles(), past = back(newest(), place);
    frame_end = c - (past > N - AHEAD ? (int)past - N : (int)past) * (US / 40);
    if (crc)
        count.bad++;
    else
        count.good++;
    return !crc;
}

// Some transmitters send a plain carrier before the packet, up to 0.1 ms. Searching it takes time
// that is missing afterwards. In the last 8 us of a carrier all turns are the same
static bool plain(void) {
    uint32_t at = back(newest(), 325);
    int a = dc_i >> 10, b = dc_q >> 10, u = 0, v = 0, low = 1 << 30, high = -(1 << 30);
    uint32_t p = 0;
    for (int k = 0; k < 17; k++) {
        uint32_t w = cyw_radio_sample(at);
        int i = I(w) - a, q = Q(w) - b;
        if (k) {
            int t = q * u - i * v;
            low = t < low ? t : low, high = t > high ? t : high;
            p += (uint32_t)(i * i + q * q) >> 4;
        }
        u = i, v = q;
        at += 20;
        if (at >= N)
            at -= N;
    }
    return (uint32_t)(high - low) < p / 3;
}

static bool hear(const uint8_t *first, const uint8_t *second, nrf24_packet_t *h) {
    if (look() < noise * LOUD) {
        may_resume = false;
        return false;
    }
    count.loud++;
    uint32_t at = back(newest(), 330 + 40 * (rate == 1 ? 2 : 12)), began = cyw_cycles(), t;
    bool skipped = false;
    // At 2 Mb/s a carrier must not be searched at all, so wait until only the new signal is in view
    while (t = cyw_cycles() - began, t < 1000 * US) {
        if (plain())
            skipped = true;
        else if (skipped || rate != 1 || t > 8 * US)
            break;
    }
    if (skipped)
        at = back(newest(), 40 * (rate == 1 ? 21 : 26));
    else if (may_resume && back(newest(), resume) < N - AHEAD - 1200)
        at = resume;
    may_resume = false;
    return frame(at, first, second, h);
}

CYW_CALL(void, send, const nrf24_message_t *m, nrf24_sent_t *r) {
    static uint32_t pid;
    memset(r, 0, sizeof *r);
    if (m->length > 32)
        return;
    pid = (pid + 1) & 3;
    make_packet(m->to, pid, m->noack, m->data, m->length);
    while (r->tries < m->tries && !r->ok) {
        r->tries++;
        transmit(cyw_cycles());
        if (m->noack) {
            r->ok = 1;
            return;
        }
        // The answer comes after 130 us, until then the receiver still settles
        while ((int32_t)(cyw_cycles() - sent_at) < (int32_t)(60 * US)) {
        }
        while ((int32_t)(cyw_cycles() - sent_at) < (int32_t)(m->delay_us * US) && !r->ok) {
            nrf24_packet_t h;
            if (hear(m->to, m->to, &h)) {
                r->ok = 1, r->length = h.length;
                r->dbm = cyw_radio_dbm(strength);
                memcpy(r->data, h.data, 32);
            }
        }
    }
}

static uint32_t gain;
static int power;

static int tune_to(uint32_t channel) {
    int e = cyw_radio_tune(2400 + channel);
    if (e < 0)
        return e;
    cyw_radio_power(power);
    cyw_radio_gain_narrow(gain);
    find_noise();
    return CYW_OK;
}

CYW_CALL(int, start, uint32_t channel, uint32_t speed, int dbm) {  // channel 0 to 83, 2400 MHz + it
    int e = cyw_radio_start();
    if (e)
        return e;
    runs = false;
    rate = speed, per = 4, stride = speed == 0 ? 10 : speed == 1 ? 5 : 40;
    power = dbm, gain = 0;
    e = tune_to(channel);
    while (!e && noise < 100 && gain < 7)
        gain++, e = tune_to(channel);
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i << 8;
        for (int k = 0; k < 8; k++)
            v = (v << 1 & 0xffff) ^ (v >> 15 ? 0x1021 : 0);
        crc_table[i] = v;
    }
    runs = !e;
    return e;
}

void cyw_loop(void) {
    static uint32_t last_crc, last_pid = 9;
    if (!runs)
        return;
    for (int i = 0; i < 40; i++) {
        nrf24_packet_t h;
        uint32_t open = pipes;  // the host changes it at any time
        if (!(open & 63) || !hear(open & 1 ? address : 0, open & 62 ? address + 6 : 0, &h))
            continue;
        h.ms = cyw_time_ms(), h.us = cyw_time_us() - (cyw_cycles() - frame_end) / US;
        uint32_t c = h.pid | h.length << 2;  // the same again: its acknowledgement was lost
        for (int k = 0; k < h.length; k++)
            c = (c ^ h.data[k]) * 16777619u;
        bool twice = h.pid == last_pid && c == last_crc;
        last_pid = h.pid, last_crc = c;
        if (answers && !h.noack) {
            uint8_t a[8];
            memcpy(a, h.pipe ? address + 6 : address, 5);
            if (h.pipe > 1)
                a[0] = others[h.pipe - 2];
            uint32_t was = fixed;
            fixed = 0;
            make_packet(a, h.pid, false, ack_payload + 1,
                        ack_payload[0] <= 32 ? ack_payload[0] : 0);
            fixed = was;
            transmit(frame_end + ack_us * US);
            h.answered = 1;
            count.acks++;
        }
        h.dbm = cyw_radio_dbm(strength);
        if (twice)
            count.twice++;
        else
            cyw_push(packets, &h);
        return;
    }
}
