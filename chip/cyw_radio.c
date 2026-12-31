// SPDX-License-Identifier: MIT
#include "cyw_radio.h"
extern const uint16_t cyw_chan_tab[14][33];  // from the firmware in pico-sdk, see tools/chan_tab.py
uint32_t cyw_phy[0x400] __attribute__((aligned(16)));  // structures the ROM wants, mostly zeros
static uint32_t lcn[0x400] __attribute__((aligned(16))), shared[0x80] __attribute__((aligned(16)));
#define P8(p, o)  (*(uint8_t *)((uint8_t *)(p) + (o)))
#define P16(p, o) (*(uint16_t *)((uint8_t *)(p) + (o)))
#define P32(p, o) (*(uint32_t *)((uint8_t *)(p) + (o)))
#define PH        ((uint32_t)cyw_phy)

static bool narrow;     // the filter of cyw_radio_gain_narrow() is set
static uint32_t tuned;  // Hz, 0 = the last tuning failed

static void filter(bool on);
static uint32_t narrow_step;
static uint16_t iq_a, iq_b;

static uint32_t mix(uint32_t h, uint32_t a, uint32_t end) {
    for (; a < end; a += 4)
        h = (h ^ REG32(a)) * 16777619u;
    return h;
}

uint32_t cyw_rom_hash(void) {  // the radio code and its tables
    REG32(SOCSRAM_PATCH_CONTROL) &= ~SOCSRAM_PATCH_CONTROL_ON_M;
    return mix(mix(mix(2166136261u, 0x86b000, 0x875000), 0x890000, 0x891000), 0x89d000, 0x89f000);
}

bool cyw_rom_ok(void) {
    return cyw_rom_hash() == 0x09a90c09;
}

static uint32_t rom_timer(void) {
    return cyw_cycles();
}

static bool wait(volatile uint32_t *a, uint32_t m) {
    for (int i = 0; i < 1000; i++) {
        if (*a & m)
            return true;
        cyw_wait_us(10);
    }
    return false;
}

#define NEED(step, ok)                                                                             \
    do {                                                                                           \
        if (!(ok)) {                                                                               \
            printf("the radio did not start, step %d\n", step);                                    \
            return CYW_E_RADIO;                                                                    \
        }                                                                                          \
    } while (0)

// Finds the zero of the receiver, 0.1 to 0.4 ms
static void dc_calibration(void) {
    CYW_ROM(ROM_RX_OFF, PH, 1);
    CYW_ROM(ROM_DC_CAL, PH, 3, 10);
    CYW_ROM(ROM_RX_OFF, PH, 0);
}

static void own_zero(bool on) {  // true = the zero is what PHY_DC_I and PHY_DC_Q say
    phy_m(PHY_GAIN_FRONT, PHY_GAIN_FRONT_DC_M, on ? PHY_GAIN_FRONT_DC_M : 0);
    phy_m(PHY_MANUAL_A, PHY_MANUAL_A_DC_M, on ? PHY_MANUAL_A_DC_M : 0);
}

int cyw_radio_start(void) {
    if (!cyw_rom_ok())
        return CYW_E_ROM;
    uint32_t aes = REG32(0x3c0);      // from start.c, the AES of the ROM needs it
    memset((void *)0x100, 0, 0x300);  // where the ROM looks for functions and variables in RAM
    REG32(0x3c0) = aes;
    REG32(0x124) = (uint32_t)rom_timer;
    REG32(0x3b4) = CYW_BOX->mhz;  // [0x3d0] = 0: no messages
    tuned = 2437000000;
    memset(cyw_phy, 0, sizeof cyw_phy);
    memset(lcn, 0, sizeof lcn);
    memset(shared, 0, sizeof shared);
    P32(cyw_phy, 0x38) = (uint32_t)shared;
    P32(cyw_phy, 0x40) = (uint32_t)lcn;
    P32(cyw_phy, 0x44) = MAC_BASE;
    P16(cyw_phy, 0x52) = 0x1000 | 6;
    P32(cyw_phy, 0xdc) = 37400000;  // channel, crystal
    P16(lcn, 0x568) = 0xffff;
    P16(lcn, 0x56a) = 0x12;
    P16(lcn, 0x56e) = 0x12;
    P8(lcn, 0x570) = 0xff;
    P16(lcn, 0x602) = -69;
    P16(lcn, 0x604) = -75;
    P32(lcn, 0x620) = (uint32_t)cyw_chan_tab;

    REG32(MAC_WRAP + AI_RESETCTRL) = 1;
    cyw_wait_us(10);
    REG32(MAC_WRAP + AI_IOCTRL) = 0x2057;
    cyw_wait_us(1);  // MAC core out of reset
    REG32(MAC_WRAP + AI_RESETCTRL) = 0;
    cyw_wait_us(2);
    REG32(MAC_WRAP + AI_IOCTRL) = 0x2055;
    cyw_wait_us(2);
    REG32(MAC_CONTROL) = 0x04000400;
    REG32(MAC_CLOCK) |= MAC_CLOCK_REQ_M;
    cyw_wait_us(100);
    NEED(2, wait(&REG32(MAC_CLOCK), MAC_CLOCK_ON_M));
    REG32(MAC_WRAP + AI_IOCTRL) = 0x205d;
    cyw_wait_us(2);
    REG32(MAC_WRAP + AI_IOCTRL) = 0x2053;
    cyw_wait_us(1);
    REG32(MAC_WRAP + AI_IOCTRL) = 0x2055;
    cyw_wait_us(1);
    REG16(MAC_PHY_PLL) |= MAC_PHY_PLL_REQ_M;
    int i = 0;
    while (!(REG16(MAC_PHY_PLL) & MAC_PHY_PLL_ON_M) && ++i < 1000)
        cyw_wait_us(10);
    NEED(3, i < 1000);
    NEED(4, (REG16(MAC_PHY_VERSION) >> 8 & 15) == 12);
    // Rate of the MAC timers and slots; the reset value is for 88 MHz
    uint32_t step = ((1u << 26) + CYW_BOX->mhz / 2) / CYW_BOX->mhz;
    REG16(MAC_TIME_STEP_LO) = step;
    REG16(MAC_TIME_STEP_HI) = step >> 16;

    CYW_ROM(ROM_PHY_PULSE, PH);
    CYW_ROM(ROM_PHY_PRE, PH);
    for (i = 0; i < 5; i++)
        CYW_ROM(ROM_TABLE_WRITE, PH, 0x890a48 + 20 * i);
    for (i = 0; i < 3; i++)
        CYW_ROM(ROM_TABLE_WRITE, PH, 0x890a08 + 20 * i);
    CYW_ROM(ROM_PHY_WRITE_LIST, PH, 0x89e09a, 0x28);
    CYW_ROM(ROM_PHY_WRITE_LIST, PH, 0x89dd8c, 5);
    CYW_ROM(ROM_PHY_WRITE_LIST, PH, 0x89e036, 6);
    CYW_ROM(ROM_RADIO_INIT, PH);
    CYW_ROM(ROM_RX_OFF, PH, 1);
    CYW_ROM(ROM_RADIO_TUNE, PH, 6);
    NEED(5, radio_r(RADIO_LO_STATUS) & 1);
    CYW_ROM(ROM_CHANNEL_PHY, PH, 6);
    CYW_ROM(ROM_CHANNEL_MORE, PH, 6);
    CYW_ROM(ROM_LOWPASS, PH, 2, 2, 2, 1);
    CYW_ROM(ROM_DC_CAL, PH, 3, 10);
    CYW_ROM(ROM_AGC_INIT, PH);
    CYW_ROM(ROM_RX_OFF, PH, 0);
    phy_m(PHY_RX_ENABLE, 0x200, 0x200);
    phy_m(0x805, 0x10, 0x10);
    phy_m(0x304, 1, 1);
    phy_m(0x315, 0xf, 10);
    phy_m(0x327, 0xfff, 0xfff);
    own_zero(false);
    narrow = true;  // perhaps, from the program before
    filter(false);
    cyw_radio_antenna(true);
    dc_calibration();  // the one above often ends wrong: then no Wi-Fi frame of 1 to 11 Mb/s is
                       // read
    return 0;
}

// LOCKED reads 1 at any frequency, even far outside the range. The result of the calibration tells
// more: 5 = good. Between 2766 and 2860 MHz it sometimes reads 3 or 15 although the frequency is
// right; a real failure ends with the first or the last capacitor code.
static bool on_frequency(uint32_t f) {
    uint32_t code = radio_r(RADIO_VCO_CODE);
    return (radio_r(RADIO_LO_STATUS) & RADIO_LO_STATUS_RESULT_M) == 5 ||
           (f >= CYW_RADIO_MHZ_MIN && f <= CYW_RADIO_MHZ_MAX && code > 0 && code < 4088);
}

int cyw_radio_tune(uint32_t mhz) {
    return mhz > 4000 ? CYW_E_TUNE : cyw_radio_tune_hz(mhz * 1000000);
}

int cyw_radio_tune_hz(uint32_t hz) {
    if (!hz)
        return CYW_E_TUNE;
    // radio register of each column of the table, from column 2 on
    static const uint8_t col[31] = {0x62, 0x53, 0x54, 0x57, 0x58, 0x64, 0x51, 0x5c,
                                    0x5d, 0x5a, 0x5b, 0x63, 0x56, 0x59, 0x61, 0x55,
                                    0x5f, 0x52, 0x4e, 0x4f, 0x4d, 0x4c, 0x4a, 0x4b,
                                    0x48, 0x49, 0x45, 0x46, 0x18, 0x3c, 0x86};
    uint32_t f = (hz + 500000ull) / 1000000, k = f <= 2412 ? 0 : (f - 2412 + 2) / 5;
    tuned = hz;
    if (k > 12)
        k = 12;
    const uint16_t *row = cyw_chan_tab[k];  // the nearest channel, only the divider differs
    uint32_t div = (hz * 15728640ull + 374000000) / 748000000;  // 2^20 / 49.8667 per MHz
    for (int i = 0; i < 31; i++)
        radio_w(col[i], col[i] == RADIO_LO_MHZ       ? f
                        : col[i] == RADIO_LO_HI      ? div >> 16
                        : col[i] == RADIO_LO_LO      ? div & 0xffff
                        : col[i] == RADIO_VCO_TIME_A ? 20  // instead of 374 and 37: 9 us, not 20.
                        : col[i] == RADIO_VCO_TIME_B ? 18  // Same result down to 5 and 4, not at 2
                                                     : row[i + 2]);
    radio_m(RADIO_TUNE_A, 0x1000, 0);
    radio_m(0x71, 0x1000, 0);
    radio_m(0x72, 0x2000, 0);
    // calibration of the oscillator, same order as the ROM (0x8720a4). Without it the radio stays
    // where it was.
    radio_m(RADIO_VCO_CAL, 0x100, 0x100);
    radio_m(0x1b, 0x700, 0);
    radio_m(RADIO_VCO_RESET, 1, 0);
    cyw_wait_us(1);
    radio_m(RADIO_VCO_RESET, 1, 1);
    radio_m(RADIO_VCO_CAL_B, 0x100, 0x100);
    radio_m(RADIO_VCO_CONTROL, 0x10, 0);
    radio_m(RADIO_VCO_CAL_B, 0x200, 0x200);
    radio_m(RADIO_VCO_CONTROL, 0x20, 0);
    cyw_wait_us(1);
    radio_m(RADIO_VCO_CONTROL, 0x10, 0x10);
    radio_m(RADIO_VCO_CONTROL, 0x20, 0x20);
    cyw_wait_us(1);
    radio_m(RADIO_VCO_CONTROL, 0x80, 0x80);
    radio_m(RADIO_VCO_CONTROL, 0x40, 0x40);
    int n = 0;
    do
        cyw_wait_us(1);
    while (!(radio_r(RADIO_LO_STATUS) & 1) && ++n < 1000);
    radio_m(RADIO_VCO_CAL, 0x100, 0);
    // The sample clock is made from the carrier: tell the PHY the ratio, or the sample rate is off
    // by f / 2437.
    uint32_t g = 1, q = ((245760000000ull << 16) + hz / 2) / hz, d5 = f % 5 ? 1 : 5;
    while (!(f & g) && g < 256)
        g <<= 1;
    phy_w(PHY_SFO_A, (hz / 1000 * 4 + 5000) / 10000);
    phy_w(PHY_SFO_B, (2621440000000ull + hz / 2) / hz);
    phy_w(PHY_RESAMPLE_A_HI, q >> 16);
    phy_w(PHY_RESAMPLE_A_LO, q & 0xffff);
    phy_w(PHY_RESAMPLE_B_HI, q >> 16);
    phy_w(PHY_RESAMPLE_B_LO, q & 0xffff);
    phy_w(PHY_RATIO_F, f / (g > 128 ? 128 : g) / (f % 3 ? 1 : 3) / d5);
    phy_w(PHY_RATIO_1280, 1280 / g / d5);
    phy_w(PHY_RATE, 0x1800 | hz / 5000000);
    phy_w(PHY_RATE_FRACTION, (hz % 5000000 * 8192ull + 312500) / 625000);
    // This correction is made for whole MHz. Above 2560 MHz it adds half a sample per period
    // instead, up to 1.5 %
    phy_m(PHY_GAIN_DIG, PHY_GAIN_DIG_DRIFT_M, f > 2560 || hz % 1000000 ? 0 : PHY_GAIN_DIG_DRIFT_M);
    cyw_wait_us(10);  // within 5 kHz after 8 us
    if (n < 1000 && on_frequency(f))
        return n + 1;
    tuned = 0;
    return CYW_E_TUNE;
}

// The chip's own gain table (ROM 0x8902b0, 0x8903e0): switch, LNA1, LNA2, gm, TIA, digital; 4 bits
// each.
static const uint32_t gains[33] = {
    0x182000, 0x182001, 0x182011, 0x182021, 0x182031, 0x182041, 0x182051, 0x182061, 0x182151,
    0x82151,  0x82161,  0x83151,  0x83161,  0x84151,  0x84161,  0x85151,  0x85161,  0x55151,
    0x55161,  0x05151,  0x05161,  0x05351,  0x05361,  0x05362,  0x05363,  0x05364,  0x05374,
    0x05384,  0x05394,  0x053a4,  0x053a5,  0x053a6,  0x053a7};

// The middle amplifier (TIA) has a filter of its own in each step. Those of step 7 are changed, and
// the narrow gains use only that step
static void filter(bool on) {
    if (on == narrow)
        return;
    radio_w(RADIO_TIA_C_7, on ? 0x70 : 0x20);
    radio_w(RADIO_TIA_R_7, on ? 0x1a : 0x5a);
    radio_w(RADIO_TIA_2_7, on ? 0x20 : 0x40);
    narrow = on;
}

static void set_gain(uint32_t v) {
    phy_m(PHY_CLOCKS, 0x120, 0x120);
    phy_w(PHY_IQ_FIX_A, iq_a);
    phy_w(PHY_IQ_FIX_B, iq_b);
    phy_m(PHY_GAIN_FRONT, 0xb800, (v >> 20 & 1) << 15 | (v >> 12 & 7) << 11);
    phy_m(PHY_GAIN_LNA1, 0xf00, (v >> 16 & 15) << 8);
    phy_m(PHY_GAIN_MID, 0x1e0f, (v >> 4 & 15) << 9 | (v >> 8 & 15));
    phy_m(PHY_GAIN_DIG, 0x3c1, (v & 15) << 6 | 1);
    phy_m(PHY_GAIN_EIGHTH, 0x1ff, 1);
    phy_m(PHY_MANUAL_A, 0x1400, 0x1400);
    phy_m(PHY_MANUAL_B, 0x80, 0x80);
    phy_m(PHY_MANUAL_C, 9, 9);
    cyw_wait_us(20);
}

void cyw_radio_iq_fix(int a, int b) {
    iq_a = a & 0x3ff, iq_b = b & 0x3ff;
    phy_w(PHY_IQ_FIX_A, iq_a);
    phy_w(PHY_IQ_FIX_B, iq_b);
}

void cyw_radio_gain(uint32_t g) {
    filter(false);
    set_gain(gains[g > CYW_RADIO_GAIN_MAX ? CYW_RADIO_GAIN_MAX : g]);
}

void cyw_radio_gain_narrow(uint32_t g) {
    filter(true);
    narrow_step = g > 7 ? 7 : g;
    set_gain(0x05170 | narrow_step);
}

int cyw_radio_temperature(void) {
    uint32_t a = phy_r(0x4a4), b = phy_r(0x480), c = phy_r(0x6da);  // the ROM leaves them changed
    uint32_t was = REG16(MAC_CAPTURE);
    REG16(MAC_CAPTURE) = was | MAC_CAPTURE_ON_A_M;  // off after a recording: 15 too high
    int raw = (int16_t)CYW_ROM(ROM_SENSE, (uint32_t)cyw_phy, 1);
    REG16(MAC_CAPTURE) = was;
    phy_w(0x4a4, a), phy_w(0x480, b), phy_w(0x6da, c);
    // Scale and zero are those of the firmware; here the reading comes with the other sign
    return (26127 - 161 * raw + 128) >> 8;
}

int cyw_radio_dbm(uint32_t power) {
    if (!power)
        power = 1;
    int n = 31 - __builtin_clz(power);                // 10 * log10(power), within 0.3 dB:
    uint32_t rest = (power << (31 - n) >> 23) & 255;  // octaves, and the rest in a straight line
    return (int)((n * 256 + rest) * 301 / 25600) - 3 * (int)narrow_step - 112;
}

static int mean(bool q) {  // of I or Q, over 40 us
    int sum = 0;
    cyw_wait_us(60);
    for (uint32_t k = 0, at = cyw_radio_newest(); k < 32; k++) {
        uint32_t w = cyw_radio_sample(at - 50 * k);
        sum += q ? cyw_radio_q40(w) : cyw_radio_i40(w);
    }
    return sum / 32;
}

static void move_zero(uint32_t reg, int v) {  // size, and bit 8 = up
    phy_w(reg, v < 0 ? -v : v | 0x100);
}

void cyw_radio_zero(void) {
    static const uint32_t reg[2] = {PHY_DC_I, PHY_DC_Q};
    own_zero(true);
    for (int tries = 0; tries < 3; tries++) {
        int v[2] = {0, 0};
        move_zero(reg[1], 0);
        for (int round = 0; round < 4; round++) {  // I, Q, and again: one moves the other
            int a = round & 1;
            for (int step = round < 2 ? 128 : 8; step; step /= 2) {
                move_zero(reg[a], v[a]);
                v[a] += mean(a) < 0 ? step : -step;
            }
            move_zero(reg[a], v[a]);
        }
        int i = mean(false), q = mean(true);
        if (i * i + q * q < 100 * 100)  // else a strong signal came in between
            break;
    }
}

void cyw_radio_gain_auto(void) {
    filter(false);
    own_zero(false);
    phy_m(PHY_MANUAL_A, 0x1400, 0);
    phy_m(PHY_MANUAL_B, 0x80, 0);
    phy_m(PHY_MANUAL_C, 9, 0);
    phy_m(PHY_GAIN_EIGHTH, 1, 0);
    phy_m(PHY_GAIN_DIG, 1, 0);
    phy_m(PHY_RX_ENABLE, 5, 0);
    cyw_wait_us(2);
    phy_m(PHY_RX_ENABLE, 1, 1);
    cyw_wait_us(20);  // the receiver restarts with the start gain
}

uint32_t cyw_radio_level(uint32_t count) {
    if (!count || count > 65535)
        return 0;
    // Without the forced clock the measurement only advances during register accesses
    uint32_t clock = REG32(MAC_WRAP + AI_IOCTRL);
    REG32(MAC_WRAP + AI_IOCTRL) = clock | AI_IOCTRL_FORCE_M;
    phy_m(PHY_CLOCKS, 0x120, 0x120);
    phy_w(PHY_POWER_COUNT, count);
    phy_m(PHY_POWER_WAIT, 0xff, 0x20);
    phy_m(PHY_POWER, 2, 0);
    phy_m(PHY_POWER, 1, 1);
    uint32_t level = 0, i = 0;
    while (phy_r(PHY_POWER) & 1 && ++i < count / 8 + 100)
        cyw_wait_us(1);
    if (!(phy_r(PHY_POWER) & 1)) {
        uint32_t a = phy_r(PHY_POWER_II_HI) << 16 | phy_r(PHY_POWER_II_LO),
                 b = phy_r(PHY_POWER_QQ_HI) << 16 | phy_r(PHY_POWER_QQ_LO);
        level = ((uint64_t)a + b) * 16 / count;
    }
    REG32(MAC_WRAP + AI_IOCTRL) = clock;
    return level;
}

void cyw_radio_busy_level(int dbm) {
    REG32(MAC_WRAP + AI_IOCTRL) |= AI_IOCTRL_FORCE_M;  // else the state is updated late
    // The same level for the end: at -94 and below, noise keeps the channel busy
    phy_m(PHY_ENERGY_OFF, PHY_ENERGY_OFF_DBM_M, (dbm & 255) << PHY_ENERGY_OFF_DBM_S);
    phy_m(PHY_ENERGY_ON, PHY_ENERGY_ON_DBM_M, (dbm & 255) << PHY_ENERGY_ON_DBM_S);
}

static void memory_on(void) {  // the memory of the samples gets its clocks
    REG16(MAC_PHY_PLL) |= MAC_PHY_PLL_CAPTURE_M;
    phy_m(PHY_CLOCKS, PHY_CLOCKS_CAPTURE_M, PHY_CLOCKS_CAPTURE_M);
}

void cyw_radio_capture(uint32_t ev, uint32_t after) {
    memory_on();
    for (uint32_t r = 0x7d0; r < 0x7ee; r++)
        if (r != 0x7df && r != 0x7e7)
            phy_w(r, 0);
    REG16(MAC_CAPTURE_START) = 0;
    REG16(MAC_CAPTURE_END) = CYW_RADIO_RING - 1;
    phy_w(PHY_CAP_SOURCE, 8);
    REG16(MAC_CAPTURE) = (REG16(MAC_CAPTURE) & ~0x32) | 0x12;
    phy_w(PHY_CAP_EVENTS, 0x8012 | ev << 5);
    phy_m(PHY_CAP_LATCH, 8, 8);
    phy_w(PHY_CAP_AFTER_LO, after & 0xffff);
    phy_w(PHY_CAP_AFTER_HI, after >> 16);
    phy_m(PHY_CAP_LATCH, 8, 0);
    phy_m(PHY_CAP_CONTROL, 1, 1);
    phy_m(PHY_CAP_CONTROL, 2, 2);
    phy_m(PHY_CAP_CONTROL, 2, 0);
    phy_w(PHY_CAP_STATE, 0x161);
    phy_m(PHY_CAP_START, 1, 1);
}

bool cyw_radio_capture_busy(void) {
    return phy_r(PHY_CAP_STATE) & 1;
}

void cyw_radio_capture_stop(void) {
    phy_m(PHY_CAP_CONTROL, 1, 0);
    phy_w(PHY_CAP_STATE, 0);
    phy_m(PHY_CAP_START, 1, 0);
    REG16(MAC_CAPTURE) &= ~0x32;
}

uint32_t cyw_radio_capture_oldest(void) {
    return (REG16(MAC_CAPTURE_POS) + 1) % CYW_RADIO_RING;
}

void cyw_radio_samples(uint32_t at, uint32_t n,
                       uint32_t *to) {  // eight loads and one store: 16.6 cycles a word, a plain
                                        // loop takes 20, the bus alone 15.6
    while (n) {
        uint32_t k = CYW_RADIO_RING - at < n ? CYW_RADIO_RING - at : n, b = k >> 3, r = k & 7;
        REG32(MAC_SAMPLE_ADDR) = at * 4;
        if (b)
            __asm volatile("1: ldr r3,[%2]\n ldr r4,[%2]\n ldr r5,[%2]\n ldr r6,[%2]\n ldr "
                           "r8,[%2]\n ldr r9,[%2]\n ldr r10,[%2]\n ldr r12,[%2]\n"
                           " stmia %0!,{r3-r6,r8-r10,r12}\n subs %1,#1\n bne 1b"
                           : "+l"(to), "+l"(b)
                           : "r"(MAC_SAMPLE_DATA)
                           : "r3", "r4", "r5", "r6", "r8", "r9", "r10", "r12", "cc", "memory");
        while (r--)
            *to++ = REG32(MAC_SAMPLE_DATA);
        n -= k;
        at = 0;
    }
}

void cyw_radio_listen(void) {
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    phy_m(PHY_CAP_SOURCE, PHY_CAP_SOURCE_WHAT_M, 1);
}

static void table(uint32_t id, uint32_t at, const void *from, uint32_t count, uint32_t bits) {
    uint32_t d[5] = {(uint32_t)from, count, id, at, bits};
    CYW_ROM(ROM_TABLE_WRITE, PH, d);
}

void cyw_radio_power(int dbm) {
    static const uint8_t digital[] = {31, 34, 38, 42,  48,  54,  59, 65,
                                      72, 80, 90, 104, 124, 152, 200};
    static const uint32_t silence;
    uint32_t v = digital[dbm < -4 ? 0 : dbm > 10 ? 14 : dbm + 4];
    // all eight stages of the PA, driven weakly: one stage alone is as strong but distorts
    phy_w(PHY_TX_GAIN_A, 0x7f18);
    phy_w(PHY_TX_GAIN_B, 0xff0f);
    phy_m(PHY_TX_DAC, PHY_TX_DAC_GAIN_M, 7 << PHY_TX_DAC_GAIN_S);
    phy_m(PHY_MANUAL_A, PHY_MANUAL_A_TX_M, PHY_MANUAL_A_TX_M);
    phy_m(PHY_TX_MANUAL, PHY_TX_MANUAL_DAC_M, PHY_TX_MANUAL_DAC_M);
    table(PHY_TAB_TX, 0x63, &v, 1, 16);
    table(PHY_TAB_TX, 0x73, &v, 1, 16);
    table(PHY_TAB_TONE, 0, &silence, 1, 32);  // the PHY's own player starts for a moment below
}

void cyw_radio_power_top(void) {
    cyw_radio_power(9);
    phy_m(PHY_TX_DAC, PHY_TX_DAC_GAIN_M, 0);  // the DAC at full swing, the samples not scaled up
}

void cyw_radio_carrier_fix(int i, int q) {
    uint32_t v = (i & 0xff) << 8 | (q & 0xff);
    table(PHY_TAB_TX, 98, &v, 1, 16);
    phy_m(PHY_DIG_FILTER, PHY_DIG_FILTER_CARRIER_M, PHY_DIG_FILTER_CARRIER_M);
}

void cyw_radio_tx_iq_fix(int a, int b) {
    uint16_t v[2] = {a & 0x3ff, b & 0x3ff};  // 16-bit entries are read as 16-bit words
    table(PHY_TAB_TX, 96, v, 2, 16);
    phy_m(PHY_DIG_FILTER, PHY_DIG_FILTER_IQ_M, PHY_DIG_FILTER_IQ_M);
}

void cyw_radio_play_load(uint32_t at, uint32_t n, const uint32_t *samples) {
    memory_on();
    cyw_radio_capture_stop();  // else it writes over them
    REG32(MAC_SAMPLE_ADDR) = at * 4;
    while (n--)
        REG32(MAC_SAMPLE_DATA) = *samples++;
}

int cyw_radio_play_on(uint32_t first, uint32_t last) {
    enum { CLOCKS = PHY_CLOCKS_PLAY_A_M | PHY_CLOCKS_PLAY_B_M | PHY_CLOCKS_PLAY_C_M };

#ifndef CYW_RADIO_PLAY_ANYWHERE
    if (tuned < 2400000000u || tuned > 2483000000u)
        return CYW_E_BAND;
#endif
    phy_m(PHY_TABLE_ACCESS, PHY_TABLE_ACCESS_ON_M, 0);  // else half of the starts are silent
    phy_m(PHY_PLAYER, PHY_PLAYER_ON_M, PHY_PLAYER_ON_M);
    phy_m(PHY_RX_ENABLE, PHY_RX_ENABLE_ON_M, 0);
    phy_m(PHY_PLAY_SOURCE, PHY_PLAY_SOURCE_WHAT_M, 0);
    phy_m(PHY_CLOCKS, CLOCKS, CLOCKS);
    phy_m(PHY_TONE_COUNT, PHY_TONE_COUNT_LAST_M, 0);
    phy_w(PHY_TONE_LOOPS, 0xffff);
    phy_w(PHY_TONE_WAIT, 0);
    phy_m(PHY_TONE, PHY_TONE_START_M, PHY_TONE_START_M);
    cyw_wait_us(2);
    CYW_ROM(ROM_TX_ON, PH, 1, 1);
    phy_m(PHY_TONE, PHY_TONE_STOP_M, PHY_TONE_STOP_M);
    cyw_radio_play_next(last, first);
    uint32_t was = REG16(MAC_CAPTURE) & ~0x1832;
    REG16(MAC_CAPTURE) = 0;  // else now and then only the carrier goes out (Schulz 2018, 6.2.11)
    REG16(MAC_CAPTURE) = was | MAC_CAPTURE_PLAY_M | MAC_CAPTURE_ON_A_M;
    return CYW_OK;
}

void cyw_radio_play_off(void) {
    phy_w(PHY_PLAY, 2);
    REG16(MAC_CAPTURE) &= ~0x832;
    CYW_ROM(ROM_TX_ON, PH, 0, 0);
    phy_m(PHY_TONE, PHY_TONE_STOP_M, PHY_TONE_STOP_M);
    cyw_wait_us(2);
    CYW_ROM(ROM_PHY_WRITE_LIST, PH, 0x89dc12, 0xb);  // back to receiving
    phy_m(PHY_RX_ENABLE, PHY_RX_ENABLE_ON_M, PHY_RX_ENABLE_ON_M);
    phy_m(PHY_PLAYER, PHY_PLAYER_ON_M, 0);
    phy_r(PHY_PLAYER);  // that write waits for the next access, and a carrier would stay on air
}

static void until(uint32_t t) {
    while ((int32_t)(cyw_cycles() - t) < 0) {
    }
}

int cyw_radio_play_at(cyw_radio_play_t *p, uint32_t at, uint32_t piece) {
    uint32_t us = CYW_BOX->mhz, now = cyw_cycles();
    if ((int32_t)(at - now) < CYW_RADIO_PLAY_LEAD)
        at = now + CYW_RADIO_PLAY_LEAD;
    until(at - CYW_RADIO_PLAY_LEAD);
    *p = (cyw_radio_play_t){.at = at, .piece = piece, .us = us, .lock = cyw_lock()};
    cyw_radio_capture_stop();
    int e = cyw_radio_play_on(piece, piece + CYW_RADIO_PIECE - 1);
    if (e) {
        cyw_unlock(p->lock);
        return e;
    }
    if ((int32_t)(cyw_cycles() - at) > 0)
        p->at = cyw_cycles();
    until(at);
    cyw_radio_play_start();
    return CYW_OK;
}

void cyw_radio_play_end(cyw_radio_play_t *p) {
    p->at += p->us;
    until(p->at - p->us / 4);  // the segment must not start again
    cyw_radio_play_off();
    cyw_unlock(p->lock);
}
