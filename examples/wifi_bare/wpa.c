#include "wpa.h"
#include <string.h>
#include "mbedtls/ccm.h"
#include "mbedtls/md.h"
#include "mbedtls/nist_kw.h"
#include "mbedtls/pkcs5.h"
#include "pico/rand.h"

enum { HEAD = 24 };  // of a frame
enum { ACK = 0x80, MIC = 0x100, SECURE = 0x200, ENCRYPTED = 0x1000, PAIR = 8, INSTALL = 0x40 };
enum { INFO = 5, COUNTER = 9, NONCE = 17, PROOF_AT = 81, LENGTH = 97, DATA = 99 };  // in a message about keys

typedef struct {
    mbedtls_ccm_context ccm;
    uint8_t key[16];
    uint64_t last;  // number of the last frame
    bool on;
} crypt_key_t;

static crypt_key_t pair, group[4];
static uint64_t sent;  // number of our last frame
static uint8_t pmk[32], ptk[60], wanted[16], ap[6], me[6], rsn[22], mine[32], theirs[32],
    counter[8];
static bool counted, made;  // made: ptk is from message 1 of this try, not old and not zeros
bool wpa_ready;
uint32_t wpa_wrong, wpa_old;

static void hmac(const uint8_t *key, uint32_t n, const uint8_t *p, uint32_t bytes, uint8_t out[20]) {
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), key, n, p, bytes, out);
}

static bool same(const uint8_t *a, const uint8_t *b, uint32_t n) {
    uint8_t x = 0;
    while (n--)
        x |= *a++ ^ *b++;
    return !x;
}

static void set(crypt_key_t *k, const uint8_t key[16], uint64_t last) {
    if (k->on && same(k->key, key, 16))  // the same once more must not start the numbers again
        return;
    mbedtls_ccm_free(&k->ccm);
    mbedtls_ccm_init(&k->ccm);
    mbedtls_ccm_setkey(&k->ccm, MBEDTLS_CIPHER_ID_AES, key, 128);
    memcpy(k->key, key, 16);
    k->last = last, k->on = true;
    if (k == &pair)
        sent = 0;
}

void wpa_password(const char *network, const char *password) {
    mbedtls_md_context_t md;
    mbedtls_md_init(&md);
    mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1);
    mbedtls_pkcs5_pbkdf2_hmac(&md, (const uint8_t *)password, strlen(password), (const uint8_t *)network,
                              strlen(network), 4096, 32, pmk);
    mbedtls_md_free(&md);
}

static void draw(void) {  // our random number, the same until the keys are there: message 1 may come twice
    for (int i = 0; i < 4; i++) {
        uint64_t v = get_rand_64();
        memcpy(mine + 8 * i, &v, 8);
    }
}

void wpa_begin(const uint8_t a[6], const uint8_t m[6], const uint8_t *r) {
    memcpy(ap, a, 6), memcpy(me, m, 6), memcpy(rsn, r, sizeof rsn);
    pair.on = wpa_ready = counted = made = false;
    memset(ptk, 0, sizeof ptk);
    for (int i = 0; i < 4; i++)
        group[i].on = false;
    draw();
}

static void make_keys(void) {  // KCK, KEK and the key for the frames, 16 bytes each
    static const char name[] = "Pairwise key expansion";
    uint8_t b[sizeof name + 76 + 1], *p = b + sizeof name, out[20];
    memcpy(b, name, sizeof name);  // with the zero at its end
    bool less = memcmp(ap, me, 6) < 0;
    memcpy(p, less ? ap : me, 6), memcpy(p + 6, less ? me : ap, 6);
    less = memcmp(theirs, mine, 32) < 0;
    memcpy(p + 12, less ? theirs : mine, 32), memcpy(p + 44, less ? mine : theirs, 32);
    for (int i = 0; i < 3; i++) {
        p[76] = i;
        hmac(pmk, 32, b, sizeof b, out);
        memcpy(ptk + 20 * i, out, 20);
    }
    made = true;
}

static bool group_key(const uint8_t *in, uint32_t n) {  // from the encrypted part of a message
    uint8_t d[256];
    size_t bytes;
    mbedtls_nist_kw_context kw;
    if (n > sizeof d || n < 24)
        return false;
    mbedtls_nist_kw_init(&kw);
    mbedtls_nist_kw_setkey(&kw, MBEDTLS_CIPHER_ID_AES, ptk + 16, 128, 0);
    int e = mbedtls_nist_kw_unwrap(&kw, MBEDTLS_KW_MODE_KW, in + DATA, n, d, &bytes, sizeof d);
    mbedtls_nist_kw_free(&kw);
    if (e)
        return false;
    static const uint8_t type[4] = {0, 0x0f, 0xac, 1};
    for (uint32_t i = 0; i + 2 <= bytes && i + 2 + d[i + 1] <= bytes && d[i + 1]; i += 2 + d[i + 1])
        if (d[i] == 0xdd && d[i + 1] == 22 && !memcmp(d + i + 2, type, 4)) {
            uint64_t last = 0;
            for (int k = 5; k >= 0; k--)
                last = last << 8 | in[65 + k];
            set(&group[d[i + 6] & 3], d + i + 8, last);
            return true;
        }
    return false;
}

int wpa_message(const uint8_t *in, uint32_t bytes, uint8_t *out, bool *new_keys) {
    *new_keys = false;
    if (bytes < DATA || in[1] != 3 || in[4] != 2)
        return 0;
    uint32_t info = in[INFO] << 8 | in[INFO + 1], n = in[LENGTH] << 8 | in[LENGTH + 1], all = 4 + (in[2] << 8 | in[3]);
    if ((info & 7) != 2 || !(info & ACK) || DATA + n > all || all > bytes || all > 512)
        return 0;
    if (counted && memcmp(in + COUNTER, counter, 8) <= 0)  // an old one
        return 0;
    if (info & MIC) {
        if (!made)  // else anybody could prove that he has the password
            return 0;
        static uint8_t copy[512];
        uint8_t proof[20];
        memcpy(copy, in, all), memset(copy + PROOF_AT, 0, 16);
        hmac(ptk, 16, copy, all, proof);
        if (!same(proof, in + PROOF_AT, 16))
            return 0;
        memcpy(counter, in + COUNTER, 8), counted = true;
    }
    uint32_t answer, more = 0;
    if (info & PAIR && !(info & MIC)) {  // 1 of 4
        memcpy(theirs, in + NONCE, 32);
        make_keys();
        answer = MIC | PAIR | 2, more = sizeof rsn;
    } else if (info & PAIR && info & INSTALL && info & ENCRYPTED) {  // 3 of 4
        if (memcmp(in + NONCE, theirs, 32) || !group_key(in, n))
            return 0;
        memcpy(wanted, ptk + 32, 16);
        answer = MIC | SECURE | PAIR | 2, *new_keys = true;
    } else if (!(info & PAIR) && info & MIC && info & ENCRYPTED) {  // a new key for the frames to everybody
        if (!group_key(in, n))
            return 0;
        answer = MIC | SECURE | 2;
    } else
        return 0;
    memset(out, 0, DATA);
    out[0] = 1, out[1] = 3, out[3] = DATA - 4 + more;
    out[4] = 2, out[INFO] = answer >> 8, out[INFO + 1] = answer;
    memcpy(out + COUNTER, in + COUNTER, 8);
    if (more) {
        memcpy(out + NONCE, mine, 32), memcpy(out + DATA, rsn, more);
        out[LENGTH + 1] = more;
    }
    uint8_t proof[20];
    hmac(ptk, 16, out, DATA + more, proof);
    memcpy(out + PROOF_AT, proof, 16);
    return DATA + more;
}

void wpa_install(void) {
    set(&pair, wanted, 0);
    wpa_ready = true;
    draw();
}

// The number, and what must not change on the way though it is not encrypted
static void around(const uint8_t *f, uint8_t nonce[13], uint8_t a[22]) {
    static const uint8_t order[6] = {7, 6, 5, 4, 1, 0};
    nonce[0] = 0;
    memcpy(nonce + 1, f + 10, 6);
    for (int i = 0; i < 6; i++)
        nonce[7 + i] = f[HEAD + order[i]];
    a[0] = f[0] & 0x8f, a[1] = (f[1] & 0xc7) | 0x40;
    memcpy(a + 2, f + 4, 18);
    a[20] = f[22] & 0x0f, a[21] = 0;
}

uint32_t wpa_seal(uint8_t *f, uint32_t n) {
    uint8_t *h = f + HEAD;
    sent++;
    f[1] |= 0x40;
    h[0] = sent, h[1] = sent >> 8, h[2] = 0, h[3] = 0x20;
    for (int i = 0; i < 4; i++)
        h[4 + i] = sent >> (16 + 8 * i);
    memset(h + CCMP_HEAD + n, 0, CCMP_PROOF);
    return HEAD + CCMP_HEAD + n + CCMP_PROOF;
}

const uint8_t *wpa_key(void) {
    return pair.key;
}

int wpa_open(uint8_t *f, uint32_t bytes, bool opened) {
    uint8_t nonce[13], a[22], *h = f + HEAD;
    if (bytes < HEAD + CCMP_HEAD + CCMP_PROOF || !(h[3] & 0x20))
        return -1;
    uint32_t n = bytes - HEAD - CCMP_HEAD - CCMP_PROOF;
    crypt_key_t *k = f[4] & 1 ? &group[h[3] >> 6] : &pair;
    uint64_t number = h[0] | h[1] << 8 | (uint64_t)(h[4] | h[5] << 8 | h[6] << 16 | (uint32_t)h[7] << 24) << 16;
    if (!k->on)
        return -1;
    if (number <= k->last) {
        wpa_old++;
        return -1;
    }
    around(f, nonce, a);
    if (!opened && mbedtls_ccm_auth_decrypt(&k->ccm, n, nonce, 13, a, 22, h + CCMP_HEAD,
                                            h + CCMP_HEAD, h + CCMP_HEAD + n, CCMP_PROOF)) {
        wpa_wrong++;
        return -1;
    }
    k->last = number;
    return n;
}
