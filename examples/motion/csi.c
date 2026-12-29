// The response of the radio channel between this board and an access point (CSI): how strong and with
// which phase each of the 52 subcarriers of 20 MHz OFDM arrives.
//
// The board does not join the network. It sends an RTS, a request for air time of 20 bytes, and the
// MAC of the access point answers it with a CTS 10 us later by itself. The hardware stops a capture
// of raw samples at that answer, and the CPU takes the response out of its two training symbols.
#include <string.h>
#include "cyw_radio.h"
#include "csi_types.h"

enum {
    RTS = 16,            // bytes without the checksum
    RTS_AT = 7680 * 4,   // in the sample memory, behind what a capture reaches in ANSWER_US
    ANSWER_US = 130,
    EVENT = 20,          // an OFDM frame begins
    AFTER = 120,         // samples captured after that
    LTF = 123,           // the training symbols begin this many samples before the event
    SEARCH = 6,          // more or less
    NEED = SEARCH + 128 + 80 + SEARCH,
};

CYW_QUEUE(csi_t, responses, 24);
CYW_SHARED(csi_count_t, count);
static const int8_t training[52] = {1, 1, -1, -1, 1,  1,  -1, 1,  -1, 1,  1, 1, 1, 1,  1, -1, -1, 1,
                                    1, -1, 1, -1, 1,  1,  1,  1,  1,  -1, -1, 1, 1, -1, 1, -1, 1, -1,
                                    -1, -1, -1, -1, 1, 1, -1, -1, 1,  -1, 1, -1, 1, 1,  1, 1};
// Signs of the SIGNAL symbol of a CTS: 14 bytes at 6 Mb/s
static const int8_t header[52] = {1,  1,  -1, 1,  1,  1, -1, 1,  1, -1, -1, -1, -1, 1, -1, -1, -1, -1,
                                  -1, 1,  1,  -1, -1, 1, 1,  -1, 1, -1, -1, -1, 1, -1, 1, -1, -1, -1,
                                  1,  1,  -1, -1, 1,  -1, 1, 1, -1, -1, -1, -1, -1, 1, -1, -1};
static int16_t wave[1024];           // cosine, 14 bits
static int8_t ltf_i[64], ltf_q[64];  // the training symbol in time, 6 bits
static uint32_t raw[NEED], rts[6];
static int16_t x[NEED], y[NEED];
static uint32_t period, next;

// ---- question ----------------------------------------------------------------------------------

static void drop(void) {  // what the MAC received
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

static void load(void) {
    for (uint32_t i = 0; i < sizeof rts; i += 4) {
        REG32(MAC_SAMPLE_ADDR) = RTS_AT + i;
        REG32(MAC_SAMPLE_DATA) = rts[i / 4];
    }
    REG16(MAC_TX_CONTROL) = 0;
    REG16(MAC_TX_MOVE) = 0;
    REG16(MAC_TX_RATE) = 0x41;  // OFDM
    REG16(MAC_TX_OFDM) = 2;     // 6 Mb/s
    REG16(MAC_TX_FROM) = RTS_AT / 4;
    REG16(MAC_TX_BYTES) = 6 + RTS;
    REG16(MAC_TX_MOVE) = 0x826;
}

static bool on_air(void) {  // false = the channel is busy
    uint32_t t = cyw_time_us();
    while (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
        if (cyw_time_us() - t > 20) {
            REG16(MAC_TX_CONTROL) = 0;
            if (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
                return false;
        }
    while (REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M && cyw_time_us() - t < 1000) {
    }
    return true;
}

static bool send(void) {
    uint32_t t = cyw_time_us();
    do {
        while (REG16(MAC_BACKOFF) && cyw_time_us() - t < 5000) {
        }
        drop();
        load();
        REG16(MAC_TX_CONTROL) =
            MAC_TX_CONTROL_START_M | MAC_TX_CONTROL_CHECKSUM_M | MAC_TX_CONTROL_LISTEN_M;
        if (on_air())
            return true;
        REG16(MAC_BACKOFF) = cyw_cycles() >> 3 & 15;  // free slots to wait
    } while (cyw_time_us() - t < 5000);
    return false;
}

// ---- answer ------------------------------------------------------------------------------------

static inline int cosine(uint32_t turn) {  // 2^32 = a whole turn
    return wave[turn >> 22];
}

static inline int sine(uint32_t turn) {
    return wave[(turn - (1u << 30)) >> 22];
}

static inline int carrier(int k) {  // 0 to 51 -> -26 to 26 without 0
    return k < 26 ? k - 26 : k - 25;
}

static int32_t angle(int64_t a, int64_t b) {  // of a + jb, 2^32 = a whole turn
    static const uint32_t step[] = {536870912, 316933406, 167458907, 85004756, 42667331, 21354465,
                                    10679838,  5340245,   2670163,   1335087,  667544,   333772};
    uint32_t t = 0;
    if (a < 0)
        a = -a, b = -b, t = 1u << 31;
    for (int i = 0; i < 12; i++) {
        int64_t c = a;
        if (b > 0)
            a += b >> i, b -= c >> i, t += step[i];
        else
            a -= b >> i, b += c >> i, t -= step[i];
    }
    return t;
}

static void dft(int at, int32_t *re, int32_t *im) {  // adds the 52 subcarriers of 64 samples
    for (int k = 0; k < 52; k++) {
        int c = carrier(k), a = 0, b = 0;
        for (uint32_t n = 0, t = 0; n < 64; n++, t += (uint32_t)c << 26) {
            int co = cosine(t) >> 4, si = sine(t) >> 4;
            a += x[at + n] * co + y[at + n] * si;
            b += y[at + n] * co - x[at + n] * si;
        }
        re[k] += a >> 4, im[k] += b >> 4;
    }
}

static void tables(void) {
    static const int32_t cos1 = 1073721611, sin1 = 6588356;  // of 1/1024 turn, 30 bits
    int64_t c = 1 << 30, s = 0;
    for (int i = 0; i < 1024; i++) {
        wave[i] = (c * 16383) >> 30;
        int64_t n = (c * cos1 - s * sin1) >> 30;
        s = (s * cos1 + c * sin1) >> 30, c = n;
    }
    for (int n = 0; n < 64; n++) {
        int a = 0, b = 0;
        for (int k = 0; k < 52; k++) {
            uint32_t t = (uint32_t)(carrier(k) * n) << 26;
            a += training[k] * cosine(t), b += training[k] * sine(t);
        }
        ltf_i[n] = a >> 12, ltf_q[n] = b >> 12;
    }
}

static void measure(void) {
    static csi_t r;
    int32_t re[52] = {0}, im[52] = {0}, sr[52] = {0}, si[52] = {0};
    cyw_radio_samples((cyw_radio_capture_oldest() + CYW_RADIO_RING - AFTER - LTF - SEARCH) %
                          CYW_RADIO_RING, NEED, raw);
    int mi = 0, mq = 0;
    for (int i = 0; i < NEED; i++) {
        x[i] = cyw_radio_i(raw[i]), y[i] = cyw_radio_q(raw[i]);
        if (i >= SEARCH && i < SEARCH + 128)
            mi += x[i], mq += y[i];
    }
    mi >>= 7, mq >>= 7;
    for (int i = 0; i < NEED; i++)
        x[i] -= mi, y[i] -= mq;
    uint32_t best = 0, at = 0;
    for (int s = 0; s <= 2 * SEARCH; s++) {  // where both symbols fit best
        uint32_t sum = 0;
        for (int h = 0; h < 128; h += 64) {
            int a = 0, b = 0;
            for (int n = 0; n < 64; n++) {
                int i = x[s + h + n], q = y[s + h + n];
                a += i * ltf_i[n] + q * ltf_q[n], b += q * ltf_i[n] - i * ltf_q[n];
            }
            a >>= 8, b >>= 8;
            sum += (uint32_t)(a * a) / 4 + (uint32_t)(b * b) / 4;
        }
        if (sum > best)
            best = sum, at = s;
    }
    int64_t a = 0, b = 0;
    for (uint32_t n = at; n < at + 64; n++) {
        a += x[n + 64] * x[n] + y[n + 64] * y[n];
        b += y[n + 64] * x[n] - x[n + 64] * y[n];
    }
    int32_t turn = angle(a, b) / 64;
    uint32_t t = 0;
    for (int i = 0; i < NEED; i++, t += turn) {  // turns the offset away
        int c = cosine(t), s = sine(t), p = x[i], q = y[i];
        x[i] = (p * c + q * s) >> 14, y[i] = (q * c - p * s) >> 14;
    }
    int from = at > 3 ? at - 3 : 0;  // a little into the guard interval
    dft(from, re, im), dft(from + 64, re, im), dft(from + 144, sr, si);
    int match = 0;
    for (int k = 0; k < 52; k++) {
        re[k] *= training[k], im[k] *= training[k];
        r.h[2 * k] = re[k] >> 7, r.h[2 * k + 1] = im[k] >> 7;
        int64_t d = (int64_t)sr[k] * re[k] + (int64_t)si[k] * im[k];
        match += (d > 0) == (header[k] > 0);
    }
    r.us = cyw_time_us();
    r.hz = ((int64_t)turn * 20000000) >> 32;
    if (match >= 46) {
        count.answers++;
        cyw_push(responses, &r);
    }
}

static void ask(void) {
    if (!send())
        return;
    cyw_radio_capture(EVENT, AFTER);  // the flag goes off some us before the frame ends
    count.questions++;
    uint32_t t = cyw_time_us();
    while (cyw_radio_capture_busy() && cyw_time_us() - t < ANSWER_US) {
    }
    bool heard = !cyw_radio_capture_busy();
    cyw_radio_capture_stop();
    REG16(MAC_CAPTURE) |= 2;  // the way from the sample memory to the transmitter stays open
    if (heard)
        measure();
    REG16(MAC_BACKOFF) = cyw_cycles() >> 3 & 15;
}

// ---- for the Pico ------------------------------------------------------------------------------

CYW_CALL(int, start, const csi_setup_t *s) {
    period = 0;
    if (s->channel < 1 || s->channel > 13)  // it transmits: never outside of the Wi-Fi channels
        return CYW_E_TUNE;
    tables();
    int e = cyw_radio_start();
    if (e)
        return e;
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
    REG16(MAC_CRYPTO) = 0x100;  // nothing is encrypted; without this nothing is sent
    REG16(MAC_TX_AUX) = 0xc0;
    REG16(MAC_IFS_CONTROL) = 0x0f07;
    REG16(MAC_EIFS) = 42 * 8;  // 50 us between frames
    REG16(MAC_BACKOFF_CONTROL) = MAC_BACKOFF_CONTROL_ON_M;
    cyw_radio_power(s->dbm);
    if ((e = cyw_radio_tune(2407 + 5 * s->channel)) < 0)
        return e;
    drop();
    cyw_radio_gain(s->gain);

    uint8_t *f = (uint8_t *)rts + 6;  // behind the PLCP header
    uint32_t v = 0xb | (RTS + 4) << 5;
    memset(rts, 0, sizeof rts);
    rts[0] = v | (__builtin_popcount(v) & 1) << 17;
    f[0] = 0xb4;
    f[2] = 10 + 44;  // us the others keep silent: until the end of the answer
    memcpy(f + 4, s->to, 6);
    memcpy(f + 10, s->from, 6);
    next = cyw_time_us();
    period = s->us;
    return CYW_OK;
}

// Fixed, the automatic gain would change the response. 0 to CYW_RADIO_GAIN_MAX
CYW_CALL(void, gain, uint32_t step) {
    cyw_radio_gain(step);
}

CYW_CALL(void, led, bool on) {
    cyw_pin_out(CYW_LED, on);
}

void cyw_loop(void) {
    if (period && (int32_t)(cyw_time_us() - next) >= 0) {
        next = cyw_time_us() + period;
        ask();
    }
}
