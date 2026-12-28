// Measures the power on one frequency after another
#include "cyw_radio.h"
#include "sweep_types.h"

enum { TIMES = 8, SAMPLES = 512 };  // at each step, 26 us each

CYW_QUEUE(sweep_t, sweeps, 6);
static uint32_t from, step, steps, setting;

CYW_CALL(int, start) {
    return cyw_radio_start();
}

// Returns the number of this setting. gain: 0 to 7, 3 dB each
CYW_CALL(uint32_t, set, uint32_t mhz, uint32_t mhz_step, uint32_t n, uint32_t gain) {
    from = mhz, step = mhz_step, steps = n > STEPS ? STEPS : n;
    cyw_radio_gain_narrow(gain);
    return ++setting;
}

void cyw_loop(void) {
    static sweep_t s;
    if (!steps)
        return;
    uint32_t t = cyw_time_us();
    for (uint32_t i = 0; i < steps; i++) {
        uint32_t sum = 0, peak = 0;
        if (cyw_radio_tune(from + i * step) > 0)
            for (int k = 0; k < TIMES; k++) {
                uint32_t p = cyw_radio_level(SAMPLES);
                p = p > 65535 ? 65535 : p;
                sum += p;
                peak = p > peak ? p : peak;
            }
        s.mean[i] = sum / TIMES;
        s.peak[i] = peak;
    }
    s.number = setting;
    s.us = cyw_time_us() - t;
    cyw_push(sweeps, &s);
}
