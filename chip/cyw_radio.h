// The 2.4 GHz radio of the CYW43439 without the Wi-Fi firmware: starts it with the code in the
// chip's ROM, tunes, sets the gain, records raw samples and sends samples of your own.
// Nothing is transmitted before cyw_radio_play_on(). Add RADIO to cyw_add_program().
#pragma once
#include "cyw_chip.h"
#include "rom.h"
extern uint32_t cyw_phy[];  // first argument of the ROM functions named "phy"

// Is this the ROM the addresses in rom.h were read from? Also turns the ROM patches off.
bool cyw_rom_ok(void);
// CYW_OK, CYW_E_ROM or CYW_E_RADIO. Leaves the receiver on channel 6 with automatic gain. About 10
// ms.
int cyw_radio_start(void);

// us until the oscillator locked, or CYW_E_TUNE. Reception was checked from 2390 to 2500
int cyw_radio_tune(uint32_t mhz);

enum { CYW_RADIO_GAIN_MAX = 32 };  // 3 dB a step, about -8 to 88 dB

void cyw_radio_gain(uint32_t step);
// The same with a narrow filter, for signals up to about 2 MHz wide: it takes away 12 dB more than
// the normal one at 3 MHz from the middle, 16 at 5, 20 at 9. Step 0 to 7, 3 dB each.
// The input stays at its full gain in all of them, so very strong signals are distorted.
// cyw_radio_gain() and cyw_radio_gain_auto() switch it off.
// Step 6 showed 15 dB more noise than it should at times, on two channels of three: not understood.
void cyw_radio_gain_narrow(uint32_t step);
// Power at the antenna in dBm for a mean of I*I + Q*Q of samples of cyw_radio_listen(), their zero
// taken away. Only for the gains of cyw_radio_gain_narrow(), and a signal about 2 MHz wide.
// It comes from the noise of the receiver: 3.5 MHz wide (measured), with a noise figure of 6 dB (a
// guess), so it can be 5 dB off. Differences are better: an ESP32-C6 changed its power in steps
// of 3 dB, and the reading followed within 1 dB from -91 to -64. Above that it rises less, and it
// never shows more than about -60. The same ESP32-C6 as a receiver reported 11 dB less than this
// for the same frames (median of 491, 2 to 16 dB for most of them).
int cyw_radio_dbm(uint32_t power);
void cyw_radio_gain_auto(void);
// A signal above the tuned frequency also shows below it, about 38 to 40 dB weaker, because I and Q
// of the receiver are not quite equal. These two numbers (-512 to 511) take most of it away, for
// samples of cyw_radio_listen() with a gain set by hand: -39.7 -> -50.4 dB with (4, 26) on a Pico W,
// -38.3 -> -54.0 with (-3, 25) on a PicoPad, and the same pair held from 2452 to 2467 MHz. Every
// board wants its own pair. To find it, send a steady carrier from another board a few MHz beside
// the tuned frequency and try pairs until the copy on the other side is smallest; b matters more.
// After cyw_radio_start(). cyw_radio_gain() and cyw_radio_gain_narrow() keep it; (0, 0) = off.
// Not tried with cyw_radio_gain_auto().
void cyw_radio_iq_fix(int a, int b);

// The zero of I and Q is somewhere else after each start, and a high gain moves it up to 2300 away,
// more than half of the range. Weak signals were lost when it lay near 1000: 24 of 48 starts of a
// PicoPad with gain_narrow(5) missed frames of -90 dBm. This moves it to less than about 50, in 2
// ms. After cyw_radio_listen(), and again after another gain or frequency
void cyw_radio_zero(void);

// Temperature of the chip in degrees Celsius, from its own sensor: after cyw_radio_start(), takes
// 0.13 ms. The Wi-Fi firmware has the same number as "phy_tempsense": both gave 28 to 30 on a
// Pico 2 W where the sensor of the RP2350 said 28. In the first seconds after the chip is switched
// on it reads about 4 less and rises.
int cyw_radio_temperature(void);
// Strength of what it hears now: 16 * mean of I*I + Q*Q over count samples (up to 65535). 0 = less
// than it can resolve: use more gain or more samples
uint32_t cyw_radio_level(uint32_t count);

// The antenna is shared. While Wi-Fi has it (after cyw_radio_start()), the Bluetooth firmware hears
// but is not heard. While Bluetooth has it, this receiver gets 23 dB less.
static inline void cyw_radio_antenna(bool wifi) {
    REG16(MAC_ANT_A) = (REG16(MAC_ANT_A) & ~MAC_ANT_A_WIFI_M) | (wifi ? MAC_ANT_A_WIFI_M : 0);
    REG16(MAC_ANT_B) = (REG16(MAC_ANT_B) & ~MAC_ANT_B_WIFI_M) | (wifi ? MAC_ANT_B_WIFI_M : 0);
}

// Samples: a ring of 8192 at 20 MS/s, 410 us. One word each: I in bits 12:0, Q in bits 28:16, both
// signed. I + jQ: signals above the tuned frequency turn forwards. Even within 1 dB up to
// 9 MHz to both sides, except the middle: 3 dB less at 0.5 MHz from it, 5 dB at 0.3.
enum { CYW_RADIO_RING = 8192, CYW_RADIO_NO_EVENT = 0 };

// Records round and round; stops `after` samples after the event. Events: docs/registers.md
void cyw_radio_capture(uint32_t event, uint32_t after);
bool cyw_radio_capture_busy(void);
void cyw_radio_capture_stop(void);
uint32_t cyw_radio_capture_oldest(void);                        // position in the ring, 0 to 8191
void cyw_radio_samples(uint32_t at, uint32_t n, uint32_t *to);  // about 17 cycles a sample; wraps

static inline int cyw_radio_i(uint32_t w) {
    return (int32_t)(w << 19) >> 19;
}

static inline int cyw_radio_q(uint32_t w) {
    return (int32_t)(w << 3) >> 19;
}

// ---- Listening without a break -----------------------------------------------------------------
// The ring can be read while it goes on. cyw_radio_listen() lets it run at 40 MS/s, 205 us long,
// and these samples have no gap in the middle. Q sits elsewhere in the word: use cyw_radio_i40()
// and cyw_radio_q40(). The CPU cannot read all of it: a sample from any place takes about 30
// cycles, the next one after it 15, and 160 MHz are 4 cycles a sample. So pick those you need.
// About half of the 30 cycles is waiting. It is free for your work between writing the address of
// the next sample to MAC_SAMPLE_ADDR (4 * place) and reading MAC_SAMPLE_DATA.
void cyw_radio_listen(void);

static inline uint32_t cyw_radio_newest(void) {  // where the last one was written, 0 to 8191
    return REG16(MAC_CAPTURE_POS);
}

static inline uint32_t cyw_radio_sample(uint32_t at) {
    REG32(MAC_SAMPLE_ADDR) = at % CYW_RADIO_RING * 4;
    return REG32(MAC_SAMPLE_DATA);
}

static inline int cyw_radio_i40(uint32_t w) {
    return (int32_t)(w << 19) >> 19;
}

static inline int cyw_radio_q40(uint32_t w) {
    return (int32_t)(w << 6) >> 19;
}

// ---- Transmitting ------------------------------------------------------------------------------
// Plays samples, 40 MS/s, from the same memory that the ring uses, so not both at once:
//     cyw_radio_power(0);                          // after cyw_radio_start()
//     cyw_radio_play_load(0, 40, samples);         // also ends a capture
//     cyw_radio_play_on(0, 39);                    // CYW_OK or CYW_E_BAND
//     cyw_radio_play_start();                      // on air
//     cyw_wait_us(100);                            // round and round
//     cyw_radio_play_off();                        // then cyw_radio_listen() again
// What you send, how strong, how long and where has to be allowed in your country. The only check
// here is that the carrier lies between 2400 and 2483 MHz.

// About -4 to 10 dBm for samples of CYW_RADIO_FULL. Compared with an ESP32-C5 beside it, on one
// board. Wi-Fi frames at 54 Mb/s stay clean up to 8
void cyw_radio_power(int dbm);
// The strongest setting that keeps Wi-Fi frames at 54 Mb/s clean: cyw_radio_power(9) with the
// attenuator of the DAC off. cyw_radio_power(10) scales the samples up until they clip
void cyw_radio_power_top(void);
// Less of the carrier in what is sent. Two numbers of -128 to 127 that belong to one board; 0, 0 is
// the start. Found by a search with a second board that listens: a tone 2.5 MHz beside the carrier,
// steps of 24, then of 6 around the best. Measured: the carrier 16 dB under the tone without it,
// 40 to 42 dB with (-3, 48) on one Pico W. It cleans a tone; Wi-Fi frames are not received better
void cyw_radio_carrier_fix(int i, int q);
// Less of the mirror image in what is sent: the same kind of pair as cyw_radio_iq_fix(), for the
// transmitter, found the same way as the carrier pair. Measured on a PicoPad: the image 29 dB under
// the tone without it, 47 dB with (28, 84); another Pico W had 39 dB with (0, 0)
void cyw_radio_tx_iq_fix(int a, int b);

enum { CYW_RADIO_FULL = 950 };  // length of the vector I, Q

static inline uint32_t cyw_radio_word(int i, int q) {  // a sample to play
    return (uint32_t)i << 16 | (q & 0xffff);
}

void cyw_radio_play_load(uint32_t at, uint32_t n, const uint32_t *samples);
// Transmitter on, about 11 us. It will play the words first to last
int cyw_radio_play_on(uint32_t first, uint32_t last);

static inline void cyw_radio_play_start(void) {
    phy_w(PHY_PLAY, 3);
}

// Goes on at `first` after the word `last`, without a gap. `last` belongs to what plays now, so
// call it while that plays: from pieces of 1 us the CPU can put together a signal of any length
static inline void cyw_radio_play_next(uint32_t last, uint32_t first) {
    REG16(MAC_PLAY_END) = last;
    REG16(MAC_PLAY_START) = first;
}

void cyw_radio_play_off(void);
