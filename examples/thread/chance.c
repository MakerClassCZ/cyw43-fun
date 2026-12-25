// Random numbers for keys. Two sources that have nothing to do with each other: the noise of the
// receiver in the Wi-Fi chip, and an oscillator in the Pico: the generator of the RP2350 with its
// own checks, or the random bit of the RP2040. Both are checked for getting stuck, SHA-256 makes a
// key from them, and every number changes that key, so old numbers cannot be found from it.
#include "chance.h"
#include <string.h>
#include "mbedtls/sha256.h"
#include "pico/stdlib.h"
#include "thread_radio.h"  // made from radio.c
#if PICO_RP2350
#include "hardware/structs/trng.h"
#else
#include "hardware/structs/rosc.h"
#endif

enum { NOISE = 256, BITS = 1536 };  // samples, bits. Far more than the 256 bits that are needed

static uint8_t key[32];

#if PICO_RP2350
static bool oscillator(uint32_t *to, uint32_t bits) {
    trng_hw->trng_debug_control = 0;  // all checks on
    for (uint32_t i = 0; i < bits / 32; i += 6) {
        for (int tries = 0;; tries++) {
            trng_hw->trng_sw_reset = 1;
            busy_wait_us(1);
            trng_hw->sample_cnt1 = 200;  // cycles from bit to bit
            trng_hw->rng_icr = ~0u;
            trng_hw->rnd_source_enable = 1;
            absolute_time_t end = make_timeout_time_ms(20);
            while (!(trng_hw->rng_isr & 0xf) && !time_reached(end))
                tight_loop_contents();
            if ((trng_hw->rng_isr & 0xf) == TRNG_RNG_ISR_EHR_VALID_BITS)
                break;
            if (tries == 10)
                return false;
        }
        for (int k = 0; k < 6; k++)
            to[i + k] = trng_hw->ehr_data[k];
    }
    trng_hw->rnd_source_enable = 0;
    return true;
}
#else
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

static bool receiver(uint32_t *to) {
    for (int i = 0; i < NOISE; i += 32)
        if (thread_radio_noise_now(to + i))
            return false;
    for (int i = 0; i < NOISE; i++) {  // the same value too often: this is no noise
        int same = 0;
        for (int k = 0; k < NOISE; k++)
            same += to[i] == to[k];
        if (same > 16)
            return false;
    }
    return true;
}

static void mix(const void *data, uint32_t n) {
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    mbedtls_sha256_update(&c, key, sizeof key);
    mbedtls_sha256_update(&c, data, n);
    mbedtls_sha256_finish(&c, key);
    mbedtls_sha256_free(&c);
}

bool chance_start(void) {
    static uint32_t raw[NOISE + BITS / 32];
    bool ok = receiver(raw) && oscillator(raw + NOISE, BITS);
    mix(raw, sizeof raw);
    memset(raw, 0, sizeof raw);
    return ok;
}

void chance_get(uint8_t *to, uint32_t n) {
    while (n) {
        uint8_t block[33], k = n < 32 ? n : 32;
        block[32] = 1;
        memcpy(block, key, 32);
        mbedtls_sha256(block, 33, block, 0);
        memcpy(to, block, k);
        block[32] = 2;
        memcpy(block, key, 32);
        mbedtls_sha256(block, 33, key, 0);
        to += k, n -= k;
    }
}
