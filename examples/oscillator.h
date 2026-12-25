// Bits from an oscillator in the Pico: the generator of the RP2350 with its own checks, or the
// random bit of the RP2040. Not even all of them are good: take many and make a key of them with a
// hash. bits: a multiple of 192. False = the oscillator is stuck
#pragma once
#include <stdbool.h>
#include "pico/stdlib.h"

#if PICO_RP2350
#include "hardware/structs/trng.h"

static bool oscillator(uint32_t *to, uint32_t bits) {
    trng_hw->trng_debug_control = 0;  // all checks on
    for (uint32_t i = 0; i < bits / 32; i += 6) {
        trng_hw->trng_sw_reset = 1;
        busy_wait_us(1);
        trng_hw->sample_cnt1 = 200;  // cycles from bit to bit
        trng_hw->rng_icr = ~0u;
        trng_hw->rnd_source_enable = 1;
        absolute_time_t end = make_timeout_time_ms(20);
        while (!(trng_hw->rng_isr & 0xf) && !time_reached(end))
            tight_loop_contents();
        if ((trng_hw->rng_isr & 0xf) != TRNG_RNG_ISR_EHR_VALID_BITS)
            return false;
        for (int k = 0; k < 6; k++)
            to[i + k] = trng_hw->ehr_data[k];
    }
    trng_hw->rnd_source_enable = 0;
    return true;
}
#else
#include "hardware/structs/rosc.h"

static bool oscillator(uint32_t *to, uint32_t bits) {
    uint32_t last = 2, same = 0;
    for (uint32_t i = 0; i < bits; i++) {
        busy_wait_us(10);
        uint32_t bit = rosc_hw->randombit & 1;
        same = bit == last ? same + 1 : 0;
        last = bit;
        if (same > 100)
            return false;
        to[i / 32] = to[i / 32] << 1 | bit;
    }
    return true;
}
#endif
