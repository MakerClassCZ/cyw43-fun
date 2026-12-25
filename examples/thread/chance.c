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
#include "../oscillator.h"
#include "thread_radio.h"  // made from radio.c

enum { NOISE = 256, BITS = 1536 };  // samples, bits. Far more than the 256 bits that are needed

static uint8_t key[33];  // the last byte: 1 makes a number, 2 the next key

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
    bool ok = receiver(raw) && oscillator(raw + NOISE, BITS);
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
