// The receiver as a stream without a gap, 1 MS/s: runs in the Wi-Fi CPU at 160 MHz.
//
// The ring goes on at 40 MS/s, more than the CPU can read. It takes every 10th sample; the narrow
// filter has weakened most of what would fold into them. Those are 4 MS/s, tuned 1 MHz too low.
// Each four of them are turned back by a quarter more each and added up, which moves the signal to
// the middle and the leak of the oscillator out of it.
//
// Samples are counted, not blocks: what is left out while tuning or because of a delay is measured
// with the CPU's clock and keeps its numbers.
#include "cyw_radio.h"
#include "cyw_stream_types.h"

enum {
    RING = CYW_RADIO_RING,
    RAW = 40,     // samples of the ring for a result
    PART = 64,    // results at a time
    FINE = 16,    // the same just before tuning, to be on time
    MARGIN = 24,  // the newest samples may not be there yet
    TOO_LATE = RING - 2 * PART * RAW,
    CYCLES = 4,  // of the CPU in a sample of the ring
};

CYW_QUEUE(cyw_stream_block_t, blocks, 48);
CYW_SHARED(cyw_stream_health_t, health);
static cyw_stream_block_t b;
static uint32_t at, fill;  // place in the ring and in the block of the next result
static uint32_t due, due_hz;
static uint32_t seen_p, seen_c;  // the newest sample at the last look, and when that was
static bool on, planned;

__attribute__((noinline)) static void tune_down(uint32_t from, uint8_t *to, uint32_t n) {
    enum { MASK = 4 * RING - 1, STEP = 4 * 10 };

    from = from * 4 & MASK;
    REG32(MAC_SAMPLE_ADDR) = from;
    int i, q;
    uint32_t w;
// Asks for the next sample first, it comes while this one is worked on
#define NEXT()                                                                                     \
    do {                                                                                           \
        w = REG32(MAC_SAMPLE_DATA);                                                                \
        from = (from + STEP) & MASK;                                                               \
        REG32(MAC_SAMPLE_ADDR) = from;                                                             \
    } while (0)
#define I cyw_radio_i40(w)
#define Q cyw_radio_q40(w)
    for (uint8_t *end = to + 2 * n; to < end; to += 2) {
        NEXT();
        i = I, q = Q;
        NEXT();
        i += Q, q -= I;
        NEXT();
        i -= I, q -= Q;
        NEXT();
        i -= Q, q += I;
        int a = i >> 3, c = q >> 3;
        __asm("ssat %0, #8, %0" : "+r"(a));
        __asm("ssat %0, #8, %0" : "+r"(c));
        to[0] = a ^ 0x80, to[1] = c ^ 0x80;
    }
}

static void filled(uint32_t n) {
    fill += n;
    if (fill < CYW_STREAM_SAMPLES)
        return;
    health.blocks++;
    if (!cyw_push(blocks, &b))
        health.lost++;
    b.sample += CYW_STREAM_SAMPLES;
    b.silent = fill = 0;
}

static void silence(uint32_t n) {
    if (n > 8 * CYW_STREAM_SAMPLES) {  // whole blocks are just missing
        uint32_t rest = CYW_STREAM_SAMPLES - fill;
        silence(rest);
        n -= rest;
        b.sample += n / CYW_STREAM_SAMPLES * CYW_STREAM_SAMPLES;
        n %= CYW_STREAM_SAMPLES;
    }
    while (n) {
        uint32_t k = CYW_STREAM_SAMPLES - fill < n ? CYW_STREAM_SAMPLES - fill : n;
        memset(b.iq + 2 * fill, 0x80, 2 * k);
        b.silent += k;
        filled(k);
        n -= k;
    }
}

static uint32_t place(uint32_t *cycles) {
    uint32_t was = cyw_lock(), p = cyw_radio_newest();
    *cycles = cyw_cycles();
    cyw_unlock(was);
    return p;
}

// Results from the one at `at` to the first after p1, the newest sample at the time c1. p0 and c0:
// the same some time before
static uint32_t between(uint32_t p0, uint32_t c0, uint32_t p1, uint32_t c1, bool tuned,
                        uint32_t *next) {
    uint32_t gone = (c1 - c0 + CYCLES / 2) / CYCLES;
    // of whole rounds the ring knows nothing, and while tuning its clock is not right
    int32_t slip = (int32_t)((p1 - p0 - gone + RING / 2) % RING) - RING / 2;
    if (!tuned)
        gone += slip;
    else if ((slip < 0 ? -slip : slip) > (health.slip < 0 ? -health.slip : health.slip))
        health.slip = slip;
    uint32_t ahead = (p0 - at) % RING;
    if (ahead >= RING - 2 * RAW)  // `at` was still to come
        ahead -= RING;
    ahead += gone;
    uint32_t n = ahead / RAW + 1;
    *next = (p1 + n * RAW - ahead) % RING;
    seen_p = p1, seen_c = c1;
    return n;
}

static void skip_to_now(uint32_t p0, uint32_t c0) {
    uint32_t c1, p1 = place(&c1);
    silence(between(p0, c0, p1, c1, false, &at));
}

static void take(uint32_t n) {
    tune_down(at, b.iq + 2 * fill, n);
    at = (at + n * RAW) % RING;
    filled(n);
}

// The ring still has the samples up to p0 after tuning, and they are read faster than overwritten
static void tune_now(void) {
    uint32_t c0, p0 = place(&c0), c1, p1, next, rest = (p0 - at - MARGIN) % RING / RAW;
    planned = false;
    if (cyw_radio_tune_hz(due_hz - 1000000) < 0)
        on = false, health.error = CYW_E_TUNE;
    p1 = place(&c1);
    uint32_t us = (c1 - c0) / (RAW * CYCLES), n = between(p0, c0, p1, c1, true, &next) - rest;
    if (rest > 2 * PART || us + rest > RING / RAW - FINE)  // else too much is overwritten
        n += rest, rest = 0;
    while (rest) {
        uint32_t k = CYW_STREAM_SAMPLES - fill < rest ? CYW_STREAM_SAMPLES - fill : rest;
        take(k);
        rest -= k;
    }
    silence(n);
    at = next;
    health.tunes++;
    if (us > health.gap)
        health.gap = us;
}

CYW_CALL(int, start) {
    on = false;
    return cyw_radio_start();
}

CYW_CALL(int, listen, uint32_t hz, uint32_t gain) {  // gain 0 to 7, 3 dB each
    on = planned = false;
    int e = cyw_radio_tune_hz(hz - 1000000);
    if (e < 0)
        return e;
    cyw_radio_gain_narrow(gain);
    cyw_radio_listen();
    cyw_radio_zero();
    cyw_wait_us(250);  // the ring is full
    memset(&health, 0, sizeof health);
    b.sample = b.silent = fill = 0;
    at = seen_p = place(&seen_c);
    blocks.queue.out = blocks.queue.in;  // what is left from before
    on = true;
    return CYW_OK;
}

// Tunes when the sample with this number arrives, or now if it has. CYW_E_BUSY: the one before is
// still to come
CYW_CALL(int, tune_at, uint32_t sample, uint32_t hz) {
    if (!on)
        return CYW_E_NOT_RUNNING;
    if (planned)
        return CYW_E_BUSY;
    if (hz < CYW_RADIO_MHZ_MIN * 1000000u + 1000000 || hz > CYW_RADIO_MHZ_MAX * 1000000u)
        return CYW_E_TUNE;
    due = sample, due_hz = hz, planned = true;
    if ((int32_t)(sample - (b.sample + fill)) <= 0) {
        tune_now();  // the caller can still get the result of an immediate change
        return health.error;
    }
    return CYW_OK;
}

CYW_CALL(void, stop) {
    on = planned = false;
    cyw_radio_capture_stop();
}

void cyw_loop(void) {
    for (int i = 0; on && i < 4; i++) {  // 0.3 ms, then calls get their turn
        uint32_t n = CYW_STREAM_SAMPLES - fill, c;
        if (n > PART)
            n = PART;
        if (planned) {
            uint32_t ahead = (place(&c) - at) % RING;
            if (ahead >= RING - 2 * RAW)
                ahead = 0;
            int32_t left = due - (b.sample + fill + ahead / RAW);
            if (left <= 0) {
                tune_now();
                continue;
            }
            if (left <= 2 * PART && n > FINE)
                n = FINE;
        }
        uint32_t behind, p;
        do {
            p = place(&c);
            behind = (p - at - n * RAW) % RING;
            if (c - seen_c > RING / 2 * CYCLES)  // something held us up, maybe for a whole round
                break;
            seen_p = p, seen_c = c;
        } while (behind >= RING - n * RAW - 2 * RAW || behind < MARGIN);  // not there yet
        if (c - seen_c > RING / 2 * CYCLES) {
            health.late++;
            skip_to_now(seen_p, seen_c);
            continue;
        }
        if (behind > health.behind)
            health.behind = behind;
        if (behind > TOO_LATE) {
            health.late++;
            skip_to_now(p, c);
            continue;
        }
        take(n);
    }
}
