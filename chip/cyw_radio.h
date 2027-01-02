// Direct access to the 2.4 GHz radio of the CYW43439 without the Wi-Fi firmware: tuning, gain, raw
// sample capture and playback. The radio is initialized with functions in the chip ROM.
// Nothing is transmitted before cyw_radio_play_on(). Add RADIO to cyw_add_program().
#pragma once
#include "cyw_chip.h"
#include "rom.h"
extern uint32_t cyw_phy[];  // first argument of the ROM functions named "phy"

// Checks that the chip ROM matches the addresses in rom.h. Also disables the ROM patches.
bool cyw_rom_ok(void);
// Starts the receiver on channel 6 with automatic gain. Takes about 10 ms. Returns CYW_OK,
// CYW_E_ROM or CYW_E_RADIO.
int cyw_radio_start(void);

// Tunes the radio, for receiving and transmitting. Takes 43 us at 160 MHz; then the frequency is
// settled. Returns the oscillator lock time in us, or CYW_E_TUNE.
// The limits of the oscillator differ per board: 2295 to 2886 MHz on a PicoPad, 2257 to 2861 MHz on
// a Pico W, and from 2307 MHz on a Pico 2 W. Reception of signals was tested only from 2390 to 2500
// MHz; the antenna and the input stage are made for 2.4 GHz.
enum { CYW_RADIO_MHZ_MIN = 2300, CYW_RADIO_MHZ_MAX = 2860 };

int cyw_radio_tune(uint32_t mhz);
// The same in Hz, in steps of 48 Hz. The crystal adds its own error, the same share of every
// frequency: two boards were 42 kHz apart.
int cyw_radio_tune_hz(uint32_t hz);

enum { CYW_RADIO_GAIN_MAX = 32 };  // 3 dB per step, about -8 to 88 dB

void cyw_radio_gain(uint32_t step);
// Sets the gain and enables a narrow filter for signals up to about 2 MHz wide. Compared with the
// default filter it attenuates 12 dB more at 3 MHz offset, 16 dB at 5 MHz and 20 dB at 9 MHz. Steps
// 0 to 7, 3 dB each. The input stage always runs at full gain, so very strong signals are
// distorted. cyw_radio_gain() and cyw_radio_gain_auto() disable the filter.
// Known issue: step 6 sometimes had 15 dB more noise than expected, on two of three channels
// tested. The cause is unknown.
void cyw_radio_gain_narrow(uint32_t step);
// Converts signal power to dBm at the antenna. `power` is the mean of I*I + Q*Q of samples from
// cyw_radio_listen() with the DC offset removed. Valid only with cyw_radio_gain_narrow() and for
// signals about 2 MHz wide.
// The scale is derived from receiver noise, using a measured bandwidth of 3.5 MHz and an assumed
// noise figure of 6 dB, so absolute values can be off by 5 dB. Relative accuracy is better: with an
// ESP32-C6 changing its power in 3 dB steps, readings were within 1 dB from -91 to -64 dBm. Above
// that the scale compresses and saturates at about -60 dBm. The ESP32-C6 as a receiver reported 11
// dB less for the same frames (median of 491, 2 to 16 dB for most of them).
int cyw_radio_dbm(uint32_t power);
void cyw_radio_gain_auto(void);
// Corrects receiver I/Q imbalance, which creates an image of each signal on the opposite side of
// the tuned frequency, 38 to 40 dB weaker. Applies to samples from cyw_radio_listen() with manual
// gain. a and b range from -512 to 511; (0, 0) disables the correction. Call it after
// cyw_radio_start(); cyw_radio_gain() and cyw_radio_gain_narrow() keep the setting. Not tested with
// cyw_radio_gain_auto().
// The values differ per board. Measured image level: -39.7 -> -50.4 dB with (4, 26) on a Pico W and
// -38.3 -> -54.0 dB with (-3, 25) on a PicoPad; the same pair worked from 2452 to 2467 MHz.
// To calibrate, transmit a carrier from another board a few MHz from the tuned frequency and search
// for the pair with the weakest image; b has the larger effect.
void cyw_radio_iq_fix(int a, int b);

// Reduces the DC offset of I and Q to less than about 50, in 2 ms. Call it after cyw_radio_listen()
// and after each gain or frequency change. It reads the samples, so cyw_radio_listen() must be
// running: without it the function sets a wrong offset. The offset differs after every start and reaches up to
// 2300 at high gain, more than half of the range. Offsets near 1000 already hide weak signals, for
// example frames at -90 dBm with gain_narrow(5).
void cyw_radio_zero(void);

// Chip temperature in degrees Celsius from the internal sensor. Call it after cyw_radio_start();
// takes 0.13 ms. Transmitting really heats the chip: by 9 degrees in 20 ms and 21 in 2 s at full
// power, most of it gone 0.1 s later. The Wi-Fi firmware provides the same value as
// "phy_tempsense": both read 28 to 30 on a Pico 2 W while the RP2350 sensor read 28. Readings start
// about 4 degrees lower in the first seconds after power-up.
int cyw_radio_temperature(void);
// Current signal level: 16 * mean of I*I + Q*Q over count samples (1 to 65535). 0 = invalid count or below the
// resolution; use more gain. Takes count / 20 us, the CPU waits. Needs neither cyw_radio_listen()
// nor cyw_radio_zero(): the DC offset does not count, and a signal closer than about 0.3 MHz to the
// tuned frequency is attenuated.
// The scale is not that of the samples of cyw_radio_listen(). With cyw_radio_gain_narrow(),
// cyw_radio_dbm(30 * level) is within about 3 dB of the strength of a signal 0.5 to 2 MHz from the
// tuned frequency.
uint32_t cyw_radio_level(uint32_t count);

// Channel busy check, for example before transmitting: cyw_radio_busy() returns true while a signal
// is stronger than `dbm` or the receiver recognizes a Wi-Fi frame. Works only with
// cyw_radio_gain_auto(), which is the default. Call cyw_radio_busy_level() first, after each
// cyw_radio_start().
// Useful levels are -90 and higher; receiver noise is at about -97. The scale is that of the signal
// strength reported for received frames, not calibrated. Tested with signals from -90 to -63 dBm.
// It returns true about 7 us after a signal starts, and in about 2% of the readings without a signal. Non-Wi-Fi signals below the level can also return
// true, in about half of the readings, because the receiver searches them for a frame.
// The level also applies to transmissions that wait for a free channel (MAC_BACKOFF and
// MAC_TX_CONTROL_LISTEN_M): at -105 dBm no frame was sent. The default is -69.
void cyw_radio_busy_level(int dbm);

static inline bool cyw_radio_busy(void) {
    return phy_r(PHY_RX_STATE) & PHY_RX_STATE_BUSY_M;
}

// Switches the shared antenna between Wi-Fi and Bluetooth. cyw_radio_start() selects Wi-Fi;
// Bluetooth can then still receive, but its transmissions do not get out. With the antenna on
// Bluetooth, signals in this receiver are 23 dB weaker.
static inline void cyw_radio_antenna(bool wifi) {
    REG16(MAC_ANT_A) = (REG16(MAC_ANT_A) & ~MAC_ANT_A_WIFI_M) | (wifi ? MAC_ANT_A_WIFI_M : 0);
    REG16(MAC_ANT_B) = (REG16(MAC_ANT_B) & ~MAC_ANT_B_WIFI_M) | (wifi ? MAC_ANT_B_WIFI_M : 0);
}

// Sample capture: a ring buffer of 8192 samples at 20 MS/s, 410 us. Each word holds a signed I in
// bits 12:0 and a signed Q in bits 28:16. In I + jQ, signals above the tuned frequency have a
// positive frequency. The response is flat within 1 dB up to 9 MHz on both sides, except around the
// center: -3 dB at 0.5 MHz offset, -5 dB at 0.3 MHz.
enum { CYW_RADIO_RING = 8192, CYW_RADIO_NO_EVENT = 0 };

// Records continuously and stops `after` samples after the event. Events: docs/registers.md
void cyw_radio_capture(uint32_t event, uint32_t after);
bool cyw_radio_capture_busy(void);
void cyw_radio_capture_stop(void);
uint32_t cyw_radio_capture_oldest(void);                        // position in the ring, 0 to 8191
void cyw_radio_samples(uint32_t at, uint32_t n, uint32_t *to);  // about 17 cycles per sample; wraps

static inline int cyw_radio_i(uint32_t w) {
    return (int32_t)(w << 19) >> 19;
}

static inline int cyw_radio_q(uint32_t w) {
    return (int32_t)(w << 3) >> 19;
}

// ---- Continuous reception ----------------------------------------------------------------------
// cyw_radio_listen() writes samples continuously at 40 MS/s; the ring buffer (205 us) can be read
// at the same time. These samples have no notch at the center frequency. The word format differs:
// use cyw_radio_i40() and cyw_radio_q40().
// The CPU cannot read every sample. A random access takes about 30 cycles and the next sequential
// sample 15, but at 160 MHz only 4 cycles are available per sample.
// About half of the 30 cycles is wait time. To use it, write 4 * index to MAC_SAMPLE_ADDR, do other
// work, then read MAC_SAMPLE_DATA.
void cyw_radio_listen(void);

static inline uint32_t cyw_radio_newest(void) {  // index of the latest sample, 0 to 8191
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
// Transmits samples at 40 MS/s. The sample memory is shared with the receive ring buffer, so
// receiving and transmitting cannot run at the same time:
//     cyw_radio_power(0);                          // after cyw_radio_start()
//     cyw_radio_play_load(0, 40, samples);         // also stops a capture
//     cyw_radio_play_on(0, 39);                    // CYW_OK or CYW_E_BAND
//     cyw_radio_play_start();                      // starts transmitting
//     cyw_wait_us(100);                            // the samples repeat
//     cyw_radio_play_off();                        // then cyw_radio_listen() again
// You are responsible for complying with local radio regulations. As a guard against a forgotten
// cyw_radio_tune(), these functions return CYW_E_BAND unless the last tuning succeeded and was
// between 2400 and 2483 MHz. For a cable, a shielded box or a licence for another band, switch
// the check off: OPTIONS -DCYW_RADIO_PLAY_ANYWHERE in cyw_add_program(). Frames sent by the Wi-Fi
// modem (modules/wifi_mac) are not checked at all.

// Transmit power, about -4 to 10 dBm for samples with amplitude CYW_RADIO_FULL. The scale is
// approximate. Wi-Fi frames at 54 Mb/s are undistorted up to 8 dBm.
void cyw_radio_power(int dbm);
// Highest power without distorting 54 Mb/s Wi-Fi frames: cyw_radio_power(9) with the DAC attenuator
// off. cyw_radio_power(10) scales the samples until they clip.
void cyw_radio_power_top(void);
// Reduces carrier leakage of the transmitter. i and q range from -128 to 127, differ per board and
// default to 0. To calibrate, transmit a tone 2.5 MHz from the carrier, measure the carrier with a
// second board, and search in steps of 24, then 6 around the best pair. On one Pico W the carrier
// was 16 dB below the tone without correction and 40 to 42 dB below it with (-3, 48). It did not
// improve the reception of Wi-Fi frames.
void cyw_radio_carrier_fix(int i, int q);
// Corrects transmitter I/Q imbalance, like cyw_radio_iq_fix() for the receiver. Calibrate it in the
// same way as cyw_radio_carrier_fix(). On a PicoPad the image was 29 dB below the tone without
// correction and 47 dB below it with (28, 84); another Pico W had 39 dB with (0, 0).
void cyw_radio_tx_iq_fix(int a, int b);

enum { CYW_RADIO_FULL = 950 };  // full-scale magnitude of the vector (I, Q)

static inline uint32_t cyw_radio_word(int i, int q) {  // packs a transmit sample
    return (uint32_t)i << 16 | (q & 0xffff);
}

void cyw_radio_play_load(uint32_t at, uint32_t n, const uint32_t *samples);
// Turns the transmitter on in about 11 us and selects the words `first` to `last` for playback
int cyw_radio_play_on(uint32_t first, uint32_t last);

static inline void cyw_radio_play_start(void) {
    phy_w(PHY_PLAY, 3);
}

// Continues playback at `first` after the word `last`, without a gap. `last` is the end of the
// segment now playing, so call this during its playback. For a signal made of many short segments
// use cyw_radio_play_at().
static inline void cyw_radio_play_next(uint32_t last, uint32_t first) {
    REG16(MAC_PLAY_END) = last;
    REG16(MAC_PLAY_START) = first;
}

void cyw_radio_play_off(void);

// Transmits a signal of any length, made of segments of 1 us (CYW_RADIO_PIECE words) without gaps,
// at an exact time. A segment is given by the position of its first word in the sample memory:
//     cyw_radio_play_load(0, 8 * CYW_RADIO_PIECE, waves);      // 8 different segments
//     cyw_radio_play_t p;
//     if (cyw_radio_play_at(&p, at, 40 * first) == CYW_OK) {   // at: time in cyw_cycles()
//         for (int i = 0; i < n; i++)
//             cyw_radio_play_then(&p, 40 * next[i]);           // waits for the right moment
//         cyw_radio_play_end(&p);
//     }
//     cyw_radio_listen();
// The code between two calls may take 100 cycles at 160 MHz. Interrupts are off from
// cyw_radio_play_at() to cyw_radio_play_end(). Used by modules/ieee802154, modules/gfsk1m and
// examples/nrf24.
enum {
    CYW_RADIO_PIECE = 40,
    CYW_RADIO_PLAY_LEAD = 2900,  // cycles to turn the transmitter on
};

typedef struct {
    uint32_t at;    // cyw_cycles() when the last segment starts, after cyw_radio_play_end() when it
                    // ended
    uint32_t late;  // segments that came too late; the signal is damaged there
    uint32_t piece;  // the last segment
    uint32_t us;     // cycles in 1 us
    uint32_t lock;
} cyw_radio_play_t;

// Starts with this segment at `at`, or as soon as possible if that is less than CYW_RADIO_PLAY_LEAD
// ahead. Measured on a Pico W: on air 0.05 to 0.3 us later. Stops a capture. Returns CYW_OK or
// CYW_E_BAND.
int cyw_radio_play_at(cyw_radio_play_t *p, uint32_t at, uint32_t piece);

static inline void cyw_radio_play_then(cyw_radio_play_t *p, uint32_t piece) {
    uint32_t from = p->at + p->us / 4;  // the segment before has surely started
    int32_t d = cyw_cycles() - from;
    if (d > (int32_t)p->us / 2)
        p->late++;
    while (d < 0)
        d = cyw_cycles() - from;
    cyw_radio_play_next(p->piece + CYW_RADIO_PIECE - 1, piece);
    p->piece = piece;
    p->at += p->us;
}

// Turns the transmitter off when the last segment is over
void cyw_radio_play_end(cyw_radio_play_t *p);
