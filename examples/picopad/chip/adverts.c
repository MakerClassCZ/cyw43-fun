// Bluetooth LE advertisements with the Wi-Fi receiver, demodulated by the CPU. The Bluetooth half
// of the chip is not used. A packet lasts at most 376 us and fits into the 410 us ring of samples:
// wait for a narrow signal, let it end, stop the ring, decode.
#include <string.h>
#include "cyw_radio.h"
#include "adverts_types.h"

enum { N = CYW_RADIO_RING, SMALL = N / 5, DWELL = 300000 };  // DWELL in us

CYW_QUEUE(advert_t, adverts, 32);
CYW_SHARED(advert_count_t, count);
static uint32_t wanted, base, channel, gain, hops, quiet, since;
static bool on;

// The receiver has a notch at its center, so it is tuned 2 MHz beside the channel. At 20 MS/s that
// is 10 samples per turn
static const int8_t turn_c[10] = {100, 81, 31, -31, -81, -100, -81, -31, 31, 81},
                    turn_s[10] = {0, 59, 95, 95, 59, 0, -59, -95, -95, -59};
static const uint16_t tuned[3] = {2404, 2428, 2478};  // for 2402, 2426 and 2480 MHz
static int side;                                      // +1: the channel is 2 MHz above

static int size(int a) {
    return a < 0 ? -a : a;
}

static int magnitude(int a, int b) {
    a = size(a), b = size(b);
    return a > b ? a + (b * 3 >> 3) : b + (a * 3 >> 3);
}

static int angle(int y, int x) {  // 65536 = a full turn
    int ax = size(x), ay = size(y);
    while ((ax | ay) >> 14)
        ax >>= 1, ay >>= 1;
    if (!(ax | ay))
        return 0;
    bool steep = ay > ax;
    int r = steep ? (ax << 14) / ay : (ay << 14) / ax;
    int a = (r * (8192 + ((2847 * (16384 - r)) >> 14))) >> 14;
    if (steep)
        a = 16384 - a;
    if (x < 0)
        a = 32768 - a;
    return y < 0 ? -a : a;
}

// The newest 40 samples: power inside the channel. narrow = that is most of all there is
static bool narrow;

static uint32_t look(void) {
    uint32_t w[40], at = (cyw_radio_newest() + N - 44) % N, in = 0, all = 1;
    int i0 = 0, q0 = 0;
    cyw_radio_samples(at, 40, w);
    for (int i = 0; i < 40; i++)
        i0 += cyw_radio_i(w[i]), q0 += cyw_radio_q(w[i]);
    i0 /= 40, q0 /= 40;
    for (int k = 0; k < 40; k += 10) {
        int r = 0, q = 0;
        for (int i = 0; i < 10; i++) {
            int x = cyw_radio_i(w[k + i]) - i0, y = cyw_radio_q(w[k + i]) - q0;
            int c = turn_c[i], s = turn_s[i] * side;
            r += x * c + y * s, q += y * c - x * s;
            all += x * x + y * y;
        }
        r /= 100, q /= 100;
        in += (uint32_t)(r * r + q * q) / 10;
    }
    narrow = in * 2 > all;
    return in / 40;
}

static int zi[SMALL], zq[SMALL];  // 4 samples per bit, the channel in the middle
static int16_t step[SMALL];       // turn of the phase during one bit, about +-90 degrees

static int demodulate(void) {
    static uint32_t raw[N];
    int i0 = 0, q0 = 0, n = SMALL;
    cyw_radio_samples(cyw_radio_capture_oldest(), N, raw);
    for (int i = 0; i < N; i++)
        i0 += cyw_radio_i(raw[i]), q0 += cyw_radio_q(raw[i]);
    i0 /= N, q0 /= N;
    for (int k = 0; k < n; k++) {  // to the middle, then sums of 5
        int r = 0, q = 0, turn = (k & 1) * 5;
        for (int i = 0; i < 5; i++) {
            int x = cyw_radio_i(raw[k * 5 + i]) - i0, y = cyw_radio_q(raw[k * 5 + i]) - q0;
            int c = turn_c[turn + i], s = turn_s[turn + i] * side;
            r += x * c + y * s, q += y * c - x * s;
        }
        zi[k] = r / 100, zq[k] = q / 100;
    }
    n--;
    for (int k = 0; k < n; k++)  // now 10 samples wide
        zi[k] += zi[k + 1], zq[k] += zq[k + 1];
    n -= 4;
    for (int k = 0; k < n; k++) {
        int a = zi[k] >> 2, b = zq[k] >> 2, c = zi[k + 4] >> 2, d = zq[k + 4] >> 2;
        int t = angle(a * d - b * c, a * c + b * d);
        step[k] = t > 32767 ? 32767 : t;
    }
    return n;
}

// Reads a packet that starts at `at`, after its access address. Returns where it ends, 0 = broken
static int packet(int at, int n, int middle, advert_t *a) {
    uint8_t b[42], white = 0x40 | (37 + channel);  // whitening register, position 0 is the top bit
    uint32_t crc = 0x555555, sent = 0;
    int length = 0, bytes = 2;
    for (int k = 0; k < bytes; k++) {
        uint32_t v = 0;
        for (int i = 0; i < 8; i++, at += 4) {
            if (at >= n)
                return 0;
            uint32_t out = white & 1;
            white = white >> 1 ^ (out ? 0x44 : 0);
            uint32_t bit = (step[at] > middle) ^ out;
            v |= bit << i;
            if (k < 2 || k < bytes - 3) {
                uint32_t t = (crc >> 23 ^ bit) & 1;
                crc = (crc << 1 & 0xffffff) ^ (t ? 0x65b : 0);
            } else
                sent = sent << 1 | bit;
        }
        b[k] = v;
        if (k == 1) {
            length = v;
            if (length < 6 || length > 37)
                return 0;
            bytes = 2 + length + 3;
        }
    }
    if (sent != crc) {
        count.bad++;
        return 0;
    }
    memset(a, 0, sizeof *a);
    a->type = b[0];
    a->length = length - 6;
    for (int i = 0; i < 6; i++)
        a->address[i] = b[7 - i];
    memcpy(a->data, b + 8, a->length);
    return at;
}

static void decode(void) {
    const uint32_t ADDRESS = 0x8e89bed6;  // of all advertisements
    int n = demodulate();
    for (int k = 0; k + 4 * (32 + 16 + 48 + 24) < n; k++) {
        int wrong = 0, best = 0, at = k, middle = 0;
        for (int i = 0; i < 32 && wrong < 3; i++)
            wrong += (step[k + 4 * i] > 0) != (ADDRESS >> i & 1);
        if (wrong > 2)
            continue;
        for (int j = k; j < k + 4; j++) {  // the best sampling point
            int s = 0;
            for (int i = 0; i < 32; i++)
                s += ADDRESS >> i & 1 ? step[j + 4 * i] : -step[j + 4 * i];
            if (s > best)
                best = s, at = j;
        }
        k = at;
        for (int i = 0; i < 32; i++)  // offset of the carrier; the address has 18 ones and 14 zeros
            middle += step[k + 4 * i];
        middle = middle / 32 - best / 32 / 8;
        count.found++;
        advert_t a;
        int end = packet(k + 128, n, middle, &a);
        if (!end)
            continue;
        uint32_t level = 0;
        for (int i = 0; i < 128; i++)
            level += magnitude(zi[k + i], zq[k + i]);
        a.level = level / 1280, a.channel = 37 + channel, a.gain = gain;
        count.good++;
        cyw_push(adverts, &a);
        k = end;
    }
}

static int tune(void) {
    channel = wanted ? wanted - 37 : hops % 3;
    // every other round with more gain, for the weak ones
    gain = base + (hops / 3 % 2 ? 4 : 0);
    hops++;
    cyw_radio_capture_stop();
    cyw_radio_gain(gain);
    side = channel == 2 ? 1 : -1;
    int e = cyw_radio_tune(tuned[channel]);
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    cyw_wait_us(500);
    uint32_t low[8];  // the quietest of 48; the noise is the 8th
    int n = 0;
    for (int i = 0; i < 48; i++) {
        uint32_t p = look();
        int j = n < 8 ? n++ : p < low[7] ? 7 : -1;
        if (j < 0)
            continue;
        for (; j && low[j - 1] > p; j--)
            low[j] = low[j - 1];
        low[j] = p;
    }
    quiet = low[7] + 1;
    since = cyw_time_us();
    return e < 0 ? e : CYW_OK;
}

// only: 37 to 39, 0 = all in turn; step: of cyw_radio_gain(), up to 28
CYW_CALL(int, start, uint32_t only, uint32_t step) {
    int e = on ? CYW_OK : cyw_radio_start();
    if (e)
        return e;
    wanted = only, base = step;
    on = true;
    return tune();
}

void cyw_loop(void) {
    if (!on)
        return;
    if (cyw_time_us() - since > DWELL)
        tune();
    for (int i = 0; i < 100; i++) {
        uint32_t t = cyw_time_us();
        if (look() < quiet * 6 || !narrow || look() < quiet * 6 || !narrow)
            continue;
        count.bursts++;
        // until it ends, or until the ring is about to lose its start
        for (int gone = 0; cyw_time_us() - t < 365 && gone < 2;)
            gone = look() < quiet * 4 ? gone + 1 : 0;
        if (cyw_time_us() - t < 110)  // too short
            continue;
        cyw_radio_capture_stop();
        decode();
        cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
        cyw_wait_us(30);
        return;
    }
}
