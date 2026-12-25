// Random numbers for keys. Two sources that have nothing to do with each other: the noise of the
// receiver in the Wi-Fi chip, and an oscillator in the Pico: the generator of the RP2350 with its
// own checks, or the random bit of the RP2040. Both are checked for getting stuck, SHA-256 makes a
// key from them, and every number changes that key, so old numbers cannot be found from it.
#include "chance.h"
#include <string.h>
#include <openthread/platform/entropy.h>
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "pico/stdlib.h"
#include "thread_radio.h"  // made from radio.c
#if PICO_RP2350
#include "hardware/structs/trng.h"
#else
#include "hardware/structs/rosc.h"
#endif

enum { NOISE = 256, BITS = 1536 };  // samples, bits. Far more than the 256 bits that are needed

static uint8_t key[33];  // the last byte: 1 makes a number, 2 the next key

#if PICO_RP2350
static bool oscillator(uint32_t *to) {
    trng_hw->trng_debug_control = 0;  // all checks on
    for (int i = 0; i < BITS / 32; i += 6) {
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
static bool oscillator(uint32_t *to) {
    uint32_t last = 2, same = 0;
    for (uint32_t i = 0; i < BITS; i++) {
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

static bool receiver(uint32_t *to) {
    for (int i = 0; i < NOISE; i += 32)
        if (thread_radio_noise_now(to + i))
            return false;
    int same = 0;
    for (int i = 1; i < NOISE; i++)
        same += to[i] == to[i - 1];
    return same < 16;
}

bool chance_start(void) {
    static uint32_t raw[NOISE + BITS / 32];
    bool ok = receiver(raw) && oscillator(raw + NOISE);
    mbedtls_sha256((uint8_t *)raw, sizeof raw, key, 0);
    mbedtls_platform_zeroize(raw, sizeof raw);
    return ok;
}

otError otPlatEntropyGet(uint8_t *to, uint16_t n) {
    while (n) {
        uint8_t block[32], k = n < 32 ? n : 32;
        key[32] = 1;
        mbedtls_sha256(key, 33, block, 0);
        key[32] = 2;
        mbedtls_sha256(key, 33, key, 0);
        memcpy(to, block, k);
        to += k, n -= k;
    }
    return OT_ERROR_NONE;
}
