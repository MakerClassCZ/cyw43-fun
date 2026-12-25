// SHA-256 and AES of the chip's ROM under the names of BearSSL, in place of its sha2small.c,
// aes_common.c and aes_big_enc.c
#include <string.h>
#include "cyw_chip.h"
#include "rom.h"
#include "inner.h"

void br_sha256_init(br_sha256_context *c) {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    c->vtable = &br_sha256_vtable;
    memcpy(c->val, start, sizeof start);
    c->count = 0;
}

static void blocks(uint32_t *state, const void *data, size_t n) {
    CYW_ROM(ROM_SHA256_BLOCKS, (uint32_t)state, data, n, 0);
}

void br_sha256_update(br_sha256_context *c, const void *data, size_t len) {
    const uint8_t *p = data;
    size_t have = c->count & 63;
    c->count += len;
    if (have) {
        size_t n = 64 - have < len ? 64 - have : len;
        memcpy(c->buf + have, p, n);
        if (have + n < 64)
            return;
        blocks(c->val, c->buf, 1);
        p += n;
        len -= n;
    }
    if (len >= 64)
        blocks(c->val, p, len / 64);
    memcpy(c->buf, p + (len & ~63u), len & 63);
}

void br_sha256_out(const br_sha256_context *c, void *to) {
    br_sha256_context t = *c;  // the caller may go on with his
    static const uint8_t fill[64] = {0x80};
    uint8_t bits[8];
    br_enc64be(bits, c->count << 3);
    br_sha256_update(&t, fill, 1 + ((55 - (size_t)c->count) & 63));
    br_sha256_update(&t, bits, 8);
    br_range_enc32be(to, t.val, 8);
}

static uint64_t get_state(const br_sha256_context *c, void *to) {
    br_range_enc32be(to, c->val, 8);
    return c->count;
}

static void set_state(br_sha256_context *c, const void *from, uint64_t count) {
    br_range_dec32be(c->val, 8, from);
    c->count = count;
}

const br_hash_class br_sha256_vtable = {
    sizeof(br_sha256_context),
    BR_HASHDESC_ID(br_sha256_ID) | BR_HASHDESC_OUT(32) | BR_HASHDESC_STATE(32) |
        BR_HASHDESC_LBLEN(6) | BR_HASHDESC_MD_PADDING | BR_HASHDESC_MD_PADDING_BE,
    (void (*)(const br_hash_class **))br_sha256_init,
    (void (*)(const br_hash_class **, const void *, size_t))br_sha256_update,
    (void (*)(const br_hash_class *const *, void *))br_sha256_out,
    (uint64_t (*)(const br_hash_class *const *, void *))get_state,
    (void (*)(const br_hash_class **, const void *, uint64_t))set_state,
};

unsigned br_aes_keysched(uint32_t *schedule, const void *key, size_t len) {
    return CYW_ROM(ROM_AES_KEY_ENCRYPT, (uint32_t)schedule, key, len * 8);
}

void br_aes_big_encrypt(unsigned rounds, const uint32_t *schedule, void *block) {
    CYW_ROM(ROM_AES_ENCRYPT, (uint32_t)schedule, rounds, block, block);
}
