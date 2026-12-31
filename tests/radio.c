// For tests/board.py and tests/air.py: the parts of cyw_radio.h that the monitor does not use.
// Only on_air() and power() set the power; without it nothing worth mentioning leaves the antenna.
#include <math.h>
#include "cyw_radio.h"
CYW_SHARED(uint32_t, seen[8192]);

CYW_CALL(int, setup, uint32_t mhz) {
    int e = cyw_radio_start();
    return e ? e : cyw_radio_tune(mhz);
}

CYW_CALL(void, ring, bool narrow, uint32_t step) {  // 205 us of what it hears
    if (narrow)
        cyw_radio_gain_narrow(step);
    else
        cyw_radio_gain(step);
    cyw_radio_listen();
    cyw_wait_us(250);
    cyw_radio_capture_stop();
    cyw_radio_samples(cyw_radio_capture_oldest(), CYW_RADIO_RING, seen);
}

CYW_CALL(uint32_t, moves) {  // is the ring written while it is read?
    cyw_radio_listen();
    uint32_t n = 0;
    for (int i = 0; i < 100; i++) {
        uint32_t at = cyw_radio_newest();
        cyw_wait_us(5);
        n += (cyw_radio_newest() - at) % CYW_RADIO_RING;
    }
    cyw_radio_capture_stop();
    return n / 100;
}

// Two pieces of 64 samples with so many turns each, the second one after the first. The upper half
// of the memory records the way to the transmitter meanwhile.
CYW_CALL(int, tones, int turns, int then) {
    static uint32_t piece[64];
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 64; i++) {
            float x = 6.2831853f * i * (k ? then : turns) / 64;
            piece[i] = cyw_radio_word(CYW_RADIO_FULL * cosf(x), CYW_RADIO_FULL * sinf(x));
        }
        cyw_radio_play_load(1000 * k, 64, piece);
    }
    int e = cyw_radio_play_on(0, 63);
    if (e)
        return e;
    cyw_radio_play_start();
    cyw_wait_us(20);
    REG16(MAC_CAPTURE_START) = 4096;
    REG16(MAC_CAPTURE_END) = 8191;
    REG16(MAC_CAPTURE) |= MAC_CAPTURE_ON_B_M;
    phy_w(PHY_CAP_SOURCE, 37);
    phy_w(PHY_CAP_EVENTS, 0x8012);
    phy_m(PHY_CAP_CONTROL, 1, 1);
    phy_m(PHY_CAP_CONTROL, 2, 2);
    phy_m(PHY_CAP_CONTROL, 2, 0);
    phy_w(PHY_CAP_STATE, 0x161);
    phy_m(PHY_CAP_START, 1, 1);
    cyw_wait_us(20);
    cyw_radio_play_next(63, 1000);
    cyw_wait_us(2);  // now it plays the second one
    cyw_radio_play_next(1063, 1000);
    cyw_wait_us(38);
    uint32_t oldest = (cyw_radio_newest() + 1) % 4096;
    phy_m(PHY_CAP_CONTROL, 1, 0);
    phy_w(PHY_CAP_STATE, 0);
    phy_m(PHY_CAP_START, 1, 0);
    REG16(MAC_CAPTURE) &= ~MAC_CAPTURE_ON_B_M;
    cyw_radio_play_off();
    cyw_radio_samples(4096 + oldest, 4096 - oldest, seen);
    cyw_radio_samples(4096, oldest, seen + 4096 - oldest);
    return 0;
}

// Segments of 1 us in this order, k = a tone of k + 1 MHz, sent many times 40 us apart. Returns the
// late segments
static void waves(void) {
    static uint32_t w[CYW_RADIO_PIECE];
    for (int k = 0; k < 8; k++) {
        for (int i = 0; i < CYW_RADIO_PIECE; i++) {
            float x = 6.2831853f * i * (k + 1) / CYW_RADIO_PIECE;
            w[i] = cyw_radio_word(CYW_RADIO_FULL * cosf(x), CYW_RADIO_FULL * sinf(x));
        }
        cyw_radio_play_load(k * CYW_RADIO_PIECE, CYW_RADIO_PIECE, w);
    }
}

CYW_CALL(int, many, const uint8_t order[128], uint32_t times) {
    cyw_radio_play_t p = {.at = cyw_cycles()};
    uint32_t late = 0;
    waves();
    while (times--) {
        int e = cyw_radio_play_at(&p, p.at + 40 * CYW_BOX->mhz, order[0] * CYW_RADIO_PIECE);
        if (e)
            return e;
        for (uint32_t i = 1; i < 128; i++)
            cyw_radio_play_then(&p, order[i] * CYW_RADIO_PIECE);
        cyw_radio_play_end(&p);
        late += p.late;
    }
    return late;
}

CYW_CALL(void, power, int dbm) {  // on_air() does it by itself
    cyw_radio_power(dbm);
}

// One tone for tests/air.py, 0 dBm with size = CYW_RADIO_FULL
CYW_CALL(int, on_air, int turns, uint32_t ms, int size) {
    static uint32_t piece[64];
    for (int i = 0; i < 64; i++) {
        float x = 6.2831853f * i * turns / 64;
        piece[i] = cyw_radio_word(size * cosf(x), size * sinf(x));
    }
    cyw_radio_power(0);
    cyw_radio_play_load(0, 64, piece);
    int e = cyw_radio_play_on(0, 63);
    if (e)
        return e;
    cyw_radio_play_start();
    cyw_wait_ms(ms);
    cyw_radio_play_off();
    return 0;
}
