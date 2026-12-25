// Checks RSA signatures up to 4096 bits, faster than BearSSL. Only public numbers here, so the time
// may depend on them.
#define RSA_WORDS 128
uint32_t br_rsa_pkcs1_sig_unpad(const unsigned char *sig, size_t len, const unsigned char *oid,
                                size_t hash_len, unsigned char *hash);  // of BearSSL

// t[0..n) += a[0..n) * b, returns the carry
static __attribute__((noinline)) uint32_t rsa_row(uint32_t *t, const uint32_t *a, uint32_t b,
                                                  uint32_t n) {
    uint32_t c = 0, x, y, d, zero = 0;
#define WORD(c, d)                                                                                 \
    "ldr %[y], [%[t]]\n ldr %[x], [%[a]], #4\n adds " c ", " c ", %[y]\n adc " d                   \
    ", %[z], #0\n umlal " c ", " d ", %[x], %[b]\n str " c ", [%[t]], #4\n"
    for (; n & 3; n--)
        __asm volatile(
            WORD("%[c]", "%[d]") "mov %[c], %[d]\n"
            : [t] "+&r"(t), [a] "+&r"(a), [c] "+&r"(c), [x] "=&r"(x), [y] "=&r"(y), [d] "=&r"(d)
            : [b] "r"(b), [z] "r"(zero)
            : "cc", "memory");
    if (n)
        __asm volatile("1:\n" WORD("%[c]", "%[d]") WORD("%[d]", "%[c]") WORD("%[c]", "%[d]")
                           WORD("%[d]", "%[c]") "subs %[n], %[n], #4\n bne 1b\n"
                       : [t] "+&r"(t), [a] "+&r"(a), [c] "+&r"(c), [n] "+&r"(n), [x] "=&r"(x),
                         [y] "=&r"(y), [d] "=&r"(d)
                       : [b] "r"(b), [z] "r"(zero)
                       : "cc", "memory");
#undef WORD
    return c;
}

static uint32_t rsa_sub(uint32_t *r, const uint32_t *a, const uint32_t *b,
                        uint32_t n) {  // returns the borrow
    uint32_t w = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t d = (uint64_t)a[i] - b[i] - w;
        r[i] = d;
        w = d >> 63;
    }
    return w;
}

static bool rsa_less(const uint32_t *a, const uint32_t *b, uint32_t n) {
    while (n--)
        if (a[n] != b[n])
            return a[n] < b[n];
    return false;
}

typedef struct {
    uint32_t n, inv, m[RSA_WORDS], a[RSA_WORDS], t[2 * RSA_WORDS];
} rsa_t;

static void rsa_reduce(rsa_t *s) {  // a = t / 2^(32 n) mod m (Montgomery)
    uint32_t n = s->n, *t = s->t, top = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t v = (uint64_t)t[i + n] + rsa_row(t + i, s->m, t[i] * s->inv, n) + top;
        t[i + n] = v;
        top = v >> 32;
    }
    if (top || !rsa_less(t + n, s->m, n))
        rsa_sub(s->a, t + n, s->m, n);
    else
        memcpy(s->a, t + n, n * 4);
}

static void rsa_square(rsa_t *s) {  // a = a * a
    uint32_t n = s->n, *t = s->t, *a = s->a, bit = 0, c = 0;
    memset(t, 0, n * 8);
    for (uint32_t i = 0; i + 1 < n; i++)
        t[n + i] = rsa_row(t + 2 * i + 1, a + i + 1, a[i], n - 1 - i);
    for (uint32_t i = 0; i < n; i++) {  // twice that, and the squares of the words
        uint64_t q = (uint64_t)a[i] * a[i], v = (uint64_t)(t[2 * i] << 1 | bit) + (uint32_t)q + c;
        bit = t[2 * i] >> 31;
        t[2 * i] = v;
        v = (uint64_t)(t[2 * i + 1] << 1 | bit) + (q >> 32) + (v >> 32);
        bit = t[2 * i + 1] >> 31;
        t[2 * i + 1] = v;
        c = v >> 32;
    }
    rsa_reduce(s);
}

static uint32_t rsa_word(const uint8_t *b, size_t len,
                         uint32_t i) {  // word i of a big-endian number, from the lowest
    uint32_t w = 0;
    for (uint32_t k = 0; k < 4; k++)
        if (4 * i + k < len)
            w |= (uint32_t)b[len - 1 - 4 * i - k] << 8 * k;
    return w;
}

static void rsa_times(rsa_t *s, const uint8_t *x, size_t len) {  // a = a * x
    uint32_t n = s->n;
    memset(s->t, 0, n * 8);
    for (uint32_t i = 0; i < n; i++)
        s->t[n + i] = rsa_row(s->t + i, s->a, rsa_word(x, len, i), n);
    rsa_reduce(s);
}

static void rsa_double(rsa_t *s, uint32_t times) {
    while (times--) {
        uint32_t c = 0;
        for (uint32_t i = 0; i < s->n; i++) {
            uint32_t w = s->a[i];
            s->a[i] = w << 1 | c;
            c = w >> 31;
        }
        if (c || !rsa_less(s->a, s->m, s->n))
            rsa_sub(s->a, s->a, s->m, s->n);
    }
}

// x^e mod n to out, as long as n without its leading zeros. 0 if the key or x make no sense
static size_t rsa_public(rsa_t *s, uint8_t *out, const uint8_t *x, size_t xl,
                         const br_rsa_public_key *k) {
    const uint8_t *m = k->n, *eb = k->e;
    size_t ml = k->nlen, el = k->elen;
    uint32_t e = 0, n, i, bits;
    for (; ml && !*m; ml--)
        m++;
    for (; el && !*eb; el--)
        eb++;
    if (ml < 64 || ml > RSA_WORDS * 4 || !(m[ml - 1] & 1) || el > 4 || xl != ml)
        return 0;
    while (el--)
        e = e << 8 | *eb++;
    if (e < 3 || !(e & 1))
        return 0;
    s->n = n = (ml + 3) / 4;
    for (i = 0; i < n; i++) {
        s->m[i] = rsa_word(m, ml, i);
        s->a[i] = rsa_word(x, xl, i);
    }
    if (!rsa_less(s->a, s->m, n))
        return 0;
    s->inv = 1;
    for (i = 0; i < 5; i++)
        s->inv *= 2 - s->m[0] * s->inv;
    s->inv = -s->inv;
    // R = 2^(32 n). 2^32 R, and from it R^2 by squaring: the exponent of 2 goes from 32 to 32 n
    memset(s->a, 0, n * 4);
    bits = 32 * n - __builtin_clz(s->m[n - 1]);
    s->a[(bits - 1) / 32] = 1u << (bits - 1) % 32;
    rsa_double(s, 32 * n - bits + 1 + 32);
    for (i = 31 - __builtin_clz(n); i--;) {
        rsa_square(s);
        if (n >> i & 1)
            rsa_double(s, 32);
    }
    rsa_times(s, x, xl);  // x R
    for (i = 31 - __builtin_clz(e); i--;) {
        rsa_square(s);
        if (e >> i & 1) {
            if (i)
                return 0;         // only exponents 2^k + 1, others are not used
            rsa_times(s, x, xl);  // takes R away too
        }
    }
    for (i = 0; i < ml; i++)
        out[ml - 1 - i] = s->a[i / 4] >> 8 * (i % 4);
    return ml;
}

static uint32_t rsa_verify(const unsigned char *x, size_t xl, const unsigned char *oid,
                           size_t hash_len, const br_rsa_public_key *k, unsigned char *hash) {
    rsa_t s;
    uint8_t *out = (uint8_t *)s.t;  // not needed any more by then
    size_t n = rsa_public(&s, out, x, xl, k);
    return n && br_rsa_pkcs1_sig_unpad(out, n, oid, hash_len, hash);
}
