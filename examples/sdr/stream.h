// The receiver behind rtl_tcp.py: 250 000 samples a second without gaps, 2301 to 2860 MHz. Needs
// both cores of the Pico and the Wi-Fi CPU at 160 MHz.
//
// Lines from the PC: F hertz, G gain 0 to 7 (3 dB each), S = stop, ? = state. To the PC: packets of
// head_t and samples, 8 bits I, 8 bits Q, or text.
// W hertz instead of F: 1 000 000 samples a second, two in a byte, the first one in the high bits.
// 2 bits I, 2 bits Q: sign (1 = negative), 1 = large. For signals below the noise, like in
// examples/lte.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SDR_HZ_MIN = 2301000000, SDR_SAMPLES = 512 };

#define SDR_HZ_MAX 2860000000u

extern uint32_t sdr_hz, sdr_gain;  // tuned to
extern bool sdr_to_pc;             // the PC wants the samples

int sdr_start(void);  // loads the program into the chip. It waits for sdr_tune() or the PC
int sdr_tune(uint32_t hz, uint32_t gain);
bool sdr_running(void);
void sdr_line(const char *line);  // from the PC, carried out in sdr_step()
int sdr_step(void);               // moves the data. Call it all the time, at least every 10 ms

// Puts the next 2 ms of samples there, 127.5 = 0. They are complete when sdr_copied() is true
void sdr_copy(uint8_t iq[2 * SDR_SAMPLES]);
bool sdr_copied(void);
