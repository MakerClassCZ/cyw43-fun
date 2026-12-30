// The receiver as a stream without a gap, 1 MS/s: runs in the Wi-Fi CPU at 160 MHz.
//
// The ring goes on at 40 MS/s, more than the CPU can read. It takes every 10th sample; the narrow
// filter has weakened most of what would fold into them. Those are 4 MS/s, tuned 1 MHz too low.
// Each four of them are turned back by a quarter more each and added up, which moves the signal to
// the middle and the leak of the oscillator out of it. The rest is up to the Pico, see main.c.
#include "cyw_radio.h"
#include "block.h"

enum {
    RING = CYW_RADIO_RING,
    PART = 64,             // results at a time
    LONG = PART * 4 * 10,  // samples of the ring for them, 64 us
    TOO_LATE = RING - 2 * LONG
};

CYW_QUEUE(block_t, blocks, 48);
CYW_SHARED(health_t, health);
static uint32_t at, number, part;
static bool on, going;

__attribute__((noinline)) static void tune_down(uint32_t from, uint8_t *to) {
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
    for (uint8_t *end = to + 2 * PART; to < end; to += 2) {
        NEXT();
        i = I, q = Q;
        NEXT();
        i += Q, q -= I;
        NEXT();
        i -= I, q -= Q;
        NEXT();
        i -= Q, q += I;
        int a = i >> 3, b = q >> 3;
        __asm("ssat %0, #8, %0" : "+r"(a));
        __asm("ssat %0, #8, %0" : "+r"(b));
        to[0] = a ^ 0x80, to[1] = b ^ 0x80;
    }
}

CYW_CALL(int, listen, uint32_t mhz, uint32_t gain) {  // 2301 to 2860; gain 0 to 7, 3 dB each
    on = going = false;
    int e = cyw_radio_tune(mhz - 1);
    if (e < 0)
        return e;
    cyw_radio_gain_narrow(gain);
    cyw_radio_listen();
    cyw_radio_zero();
    cyw_wait_us(250);  // the ring is full
    memset(&health, 0, sizeof health);
    number = 0;
    on = true;
    return CYW_OK;
}

CYW_CALL(void, stop) {
    on = false;
    cyw_radio_capture_stop();
}

CYW_CALL(int, start) {
    return cyw_radio_start();
}

void cyw_loop(void) {
    static block_t b;
    if (!on)
        return;
    if (!going) {  // from the newest sample on. The number jumps by 1000, so the Pico knows
        at = (cyw_radio_newest() - 20) % RING;
        number += 1000;
        part = 0;
        going = true;
    }
    for (int i = 0; i < 16; i++) {  // 1 ms, then calls get their turn
        uint32_t end = (at + LONG) % RING, behind;
        do
            behind = (cyw_radio_newest() - end - 4) % RING;
        while (behind >= RING - LONG - 8);  // not there yet
        if (behind > health.behind)
            health.behind = behind;
        if (behind > TOO_LATE) {
            health.late++;
            going = false;
            return;
        }
        tune_down(at, b.iq + 2 * PART * part);
        at = end;
        if (++part == SAMPLES / PART) {
            part = 0;
            b.number = number++;
            health.blocks++;
            if (!cyw_push(blocks, &b))
                health.lost++;
        }
    }
}
