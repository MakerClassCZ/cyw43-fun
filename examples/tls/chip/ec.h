// The elliptic curves for BearSSL, all from micro-ecc: P-256, P-384 and X25519
#include "uECC.h"

static uECC_Curve ec_curve(int curve) {
    return curve == BR_EC_secp256r1   ? uECC_secp256r1()
           : curve == BR_EC_secp384r1 ? uECC_secp384r1()
                                      : NULL;
}

static uint32_t ec_verify(const br_ec_impl *im, const void *h, size_t hl,
                          const br_ec_public_key *pk, const void *sig, size_t sl) {
    uECC_Curve c = ec_curve(pk->curve);
    uint8_t a[224], raw[96];  // unpacking can double the length of a bad signature
    if (!c || sl > sizeof a / 2)
        return 0;
    size_t size = uECC_curve_private_key_size(c);
    if (pk->qlen != 1 + 2 * size || pk->q[0] != 4)
        return 0;
    memcpy(a, sig, sl);
    size_t n = br_ecdsa_asn1_to_raw(a, sl), k = n / 2;
    if (!n || k > size)
        return 0;
    memset(raw, 0, sizeof raw);
    memcpy(raw + size - k, a, k);
    memcpy(raw + 2 * size - k, a + k, k);
    return uECC_verify(pk->q + 1, h, hl, raw, c);  // checks the key too
}

static void
ec_swap(uint8_t *to,
        const uint8_t *x) {  // BearSSL has the secret number of X25519 the other way round
    for (int i = 0; i < 32; i++)
        to[i] = x[31 - i];
}

// Only X of the result is filled in, that is all the key exchange reads
static uint32_t ec_mul(unsigned char *G, size_t gl, const unsigned char *x, size_t xl, int curve) {
    uECC_Curve c = ec_curve(curve);
    uint8_t s[48], k[32];
    uint32_t ok = 0;
    if (c) {
        if (xl == (size_t)uECC_curve_private_key_size(c) && gl == 1 + 2 * xl && G[0] == 4 &&
            uECC_shared_secret(G + 1, x, s, c)) {
            memcpy(G + 1, s, xl);
            memset(G + 1 + xl, 0, xl);
            ok = 1;
        }
    } else if (curve == BR_EC_curve25519 && xl == 32 && gl == 32) {
        ec_swap(k, x);
        ok = uECC_x25519_shared_secret(G, k, s);
        memcpy(G, s, 32);
        memset(k, 0, 32);
    }
    memset(s, 0, sizeof s);
    __asm volatile("" : : "r"(s), "r"(k) : "memory");  // keeps the clearing
    return ok;
}

static size_t ec_mulgen(unsigned char *R, const unsigned char *x, size_t xl, int curve) {
    uECC_Curve c = ec_curve(curve);
    if (c) {
        R[0] = 4;
        return xl == (size_t)uECC_curve_private_key_size(c) && uECC_compute_public_key(x, R + 1, c)
                   ? 1 + 2 * xl
                   : 0;
    }
    if (curve != BR_EC_curve25519 || xl != 32)
        return 0;
    uint8_t k[32];
    ec_swap(k, x);
    uECC_x25519_public_key(k, R);
    memset(k, 0, 32);
    __asm volatile("" : : "r"(k) : "memory");
    return 32;
}

// Of these three BearSSL reads the lengths and the first byte of the order
static const unsigned char *ec_order(int curve, size_t *len) {
    static const unsigned char top[] = {0xff}, top25519[] = {0x7f};
    *len = curve == BR_EC_secp384r1 ? 48 : 32;
    return curve == BR_EC_curve25519 ? top25519 : top;
}

static const unsigned char *ec_generator(int curve, size_t *len) {
    *len = curve == BR_EC_curve25519 ? 32 : curve == BR_EC_secp384r1 ? 97 : 65;
    return NULL;
}

static size_t ec_xoff(int curve, size_t *len) {
    *len = curve == BR_EC_secp384r1 ? 48 : 32;
    return curve != BR_EC_curve25519;
}

static const br_ec_impl ec_impl = {1u << BR_EC_secp256r1 | 1u << BR_EC_secp384r1 |
                                       1u << BR_EC_curve25519,
                                   ec_generator,
                                   ec_order,
                                   ec_xoff,
                                   ec_mul,
                                   ec_mulgen,
                                   NULL};
