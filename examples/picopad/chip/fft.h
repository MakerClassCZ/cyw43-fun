// Power spectrum on a CPU without floating point: 32-bit storage, 16-bit working range, one
// exponent per block. Checked against numpy: within 0.3 dB, weak lines beside strong ones
// within 1.3 dB.
#pragma once
#include <stdint.h>

typedef struct {
    int32_t r, i;
} cpx;

typedef struct {
    int16_t c, s;
} tw_t;  // c - js = exp(-2 pi i k / 2048)

static cpx X[2048];
static uint64_t ACC[2048];
// Q15, Q14, Q13, Q12, so the shift before a stage is already in the factor
static tw_t TAB[4 * 2048];

static int bits(uint32_t v) {
    return v ? 32 - __builtin_clz(v) : 0;
}

static void fft_init(void) {
    double c = 1, s = 0;
    const double dc = 0.99999529380957617151, ds = 0.0030679567629659762701;  // 2 pi / 2048
    for (int k = 0; k < 2048; k++) {
        int a = (int)(c * 32767 + (c < 0 ? -.5 : .5)), b = (int)(s * 32767 + (s < 0 ? -.5 : .5));
        for (int s_ = 0; s_ < 4; s_++)
            TAB[k + 2048 * s_] = (tw_t){(a + (1 << s_ >> 1)) >> s_, (b + (1 << s_ >> 1)) >> s_};
        double t = c * dc - s * ds;
        s = s * dc + c * ds;
        c = t;
    }
}

static inline uint32_t am(int32_t v) {
    return v ^ (v >> 31);
}

#define INL    static inline __attribute__((always_inline))
#define I13(v) ((int32_t)((v) << 19) >> 19)
#define Q13(v) ((int32_t)((v) << 3) >> 19)

static inline uint32_t rev(uint32_t v, int n) {
    uint32_t k;
    __asm("rbit %0, %1" : "=r"(k) : "r"(v));
    return k >> (32 - n);
}

#define R(x) ((x) >> 13)  // the half for rounding is already in A of four()

typedef struct {
    int r[4], i[4];
} quad;

// Hann window and four points a quarter apart, 2^16 of the input. One table entry gives the four
// windows; Q negated as in CAP16/CAP20.
INL quad four(const uint32_t *x, int q, tw_t w, int mi, int mq) {
    uint32_t A = x[0], B = x[2 * q], C = x[q], D = x[3 * q];
    int wa = 32768 - w.c, wb = 32768 + w.c, wc = 32768 + w.s, wd = 32768 - w.s;
    int ar = (I13(A) - mi) * wa + 4096, ai = (mq - Q13(A)) * wa + 4096, br = (I13(B) - mi) * wb,
        bi = (mq - Q13(B)) * wb;
    int cr = (I13(C) - mi) * wc, ci = (mq - Q13(C)) * wc, dr = (I13(D) - mi) * wd,
        di = (mq - Q13(D)) * wd;
    int ur = ar + br, ui = ai + bi, vr = ar - br, vi = ai - bi, pr = cr + dr, pi = ci + di,
        qr = cr - dr, qi = ci - di;
    return (quad){{ur + pr, vr + qi, ur - pr, vr - qi}, {ui + pi, vi - qr, ui - pi, vi + qr}};
}

static uint32_t first(const uint32_t *raw, int lg, int mi, int mq) {  // returns the bits in use
    int n = 1 << lg, st = 2048 >> lg;
    uint32_t mx = 0;
    cpx *p = X;
    if (!(lg & 1)) {
        for (int b = 0; b < n / 4; b++, p += 4) {
            int i = rev(b, lg - 2);
            quad f = four(raw + i, n / 4, TAB[i * st], mi, mq);
            for (int k = 0; k < 4; k++)
                mx |= am(p[k].r = R(f.r[k])) | am(p[k].i = R(f.i[k]));
        }
        return mx;
    }
    for (int b = 0; b < n / 8; b++, p += 8) {
        int i = rev(b, lg - 3);
        quad e = four(raw + i, n / 4, TAB[i * st], mi, mq),
             o = four(raw + i + n / 8, n / 4, TAB[i * st + 256], mi, mq);
        int r1 = R(o.r[1]), i1 = R(o.i[1]), r3 = R(o.r[3]), i3 = R(o.i[3]);
        int wr[4] = {R(o.r[0]), ((r1 + i1) * 11585 + 8192) >> 14, R(o.i[2]),
                     ((i3 - r3) * 11585 + 8192) >> 14};
        int wi[4] = {R(o.i[0]), ((i1 - r1) * 11585 + 8192) >> 14, -R(o.r[2]),
                     -(((r3 + i3) * 11585 + 8192) >> 14)};
        for (int k = 0; k < 4; k++) {
            int r = R(e.r[k]), j = R(e.i[k]);
            mx |= am(p[k].r = r + wr[k]) | am(p[k].i = j + wi[k]) | am(p[k + 4].r = r - wr[k]) |
                  am(p[k + 4].i = j - wi[k]);
        }
    }
    return mx;
}

#define TURN(x, y, w)                                                                              \
    do {                                                                                           \
        int c = (w).c, s_ = (w).s, t_ = (x * c + y * s_ + 16384) >> 15;                            \
        y = (y * c - x * s_ + 16384) >> 15;                                                        \
        x = t_;                                                                                    \
    } while (0)

// Two binary stages at once: A, B W^2k, C W^k, D W^3k. s = shift before them, known to the
// compiler.
INL uint32_t fly(cpx *p, int m, const tw_t *w1, const tw_t *w2, const tw_t *w3, int s,
                 uint32_t mx) {
    cpx *pb = p + m, *pc = pb + m, *pd = pc + m;
    int br = pb->r, bi = pb->i, cr = pc->r, ci = pc->i, dr = pd->r, di = pd->i;
    if (w1) {
        TURN(br, bi, *w2);
        TURN(cr, ci, *w1);
        TURN(dr, di, *w3);
    } else {
        br >>= s;
        bi >>= s;
        cr >>= s;
        ci >>= s;
        dr >>= s;
        di >>= s;
    }
    int ar = p->r >> s, ai = p->i >> s;
    int ur = ar + br, ui = ai + bi, vr = ar - br, vi = ai - bi, pr = cr + dr, pi = ci + di,
        qr = cr - dr, qi = ci - di;
    return mx | am(p->r = ur + pr) | am(p->i = ui + pi) | am(pb->r = vr + qi) |
           am(pb->i = vi - qr) | am(pc->r = ur - pr) | am(pc->i = ui - pi) | am(pd->r = vr - qi) |
           am(pd->i = vi + qr);
}

INL uint32_t mid(int n, int m, int s) {
    int ts = 512 / m;
    uint32_t mx = 0;
    cpx *z = X + n;
    const tw_t *T = TAB + 2048 * s;
    for (cpx *p = X; p < z; p += 4 * m)
        mx = fly(p, m, 0, 0, 0, s, mx);
    for (int k = 1; k < m; k++) {
        tw_t w1 = T[k * ts], w2 = T[2 * k * ts], w3 = T[3 * k * ts];
        for (cpx *p = X + k; p < z; p += 4 * m)
            mx = fly(p, m, &w1, &w2, &w3, s, mx);
    }
    return mx;
}

INL void
last(int n,
     int s) {  // the last two stages, without looking for the largest value; + 2 is for power()
    int m = n / 4, ts = 2048 / n;
    const tw_t *T = TAB + 2048 * s;
    for (int k = 0; k < m; k++) {
        cpx *p = X + k, *pb = p + m, *pc = pb + m, *pd = pc + m;
        const tw_t *w1 = T + k * ts, *w2 = T + 2 * k * ts, *w3 = T + 3 * k * ts;
        int br = pb->r, bi = pb->i, cr = pc->r, ci = pc->i, dr = pd->r, di = pd->i;
        TURN(br, bi, *w2);
        TURN(cr, ci, *w1);
        TURN(dr, di, *w3);
        int ar = (p->r >> s) + 2, ai = (p->i >> s) + 2;
        int ur = ar + br, ui = ai + bi, vr = ar - br, vi = ai - bi, pr = cr + dr, pi = ci + di,
            qr = cr - dr, qi = ci - di;
        p->r = ur + pr;
        p->i = ui + pi;
        pb->r = vr + qi;
        pb->i = vi - qr;
        pc->r = ur - pr;
        pc->i = ui - pi;
        pd->r = vr - qi;
        pd->i = vi + qr;
    }
}

static void power(int n, uint32_t mul, int peak) {
    cpx *p = X, *z = X + n;
    uint64_t *a = ACC;
    if (!peak) {
#define BIN                                                                                        \
    "ldrd r3, r4, [%0], #8\n asr r3, r3, #2\n asr r4, r4, #2\n mul r3, r3, r3\n mla r3, r4, r4, "  \
    "r3\n ldrd r4, r5, [%1]\n umlal r4, r5, r3, %2\n strd r4, r5, [%1], #8\n"
        __asm volatile("1:\n" BIN BIN BIN BIN "cmp %0, %3\n bne 1b"
                       : "+r"(p), "+r"(a)
                       : "r"(mul), "r"(z)
                       : "r3", "r4", "r5", "cc", "memory");
#undef BIN
        return;
    }
    for (; p < z; p++, a++) {
        int r = p->r >> 2, i = p->i >> 2;
        uint64_t v = (uint64_t)((uint32_t)(r * r) + (uint32_t)(i * i)) * mul;
        if (v > *a)
            *a = v;
    }
}

static int room(uint32_t mx) {
    int s = bits(mx) - 15;
    return s < 0 ? 0 : s;
}

// n = 256, 512, 1024 or 2048 raw words (I in bits 0-12, Q in bits 16-28), mi and mq = their mean.
// Adds |X|^2, or keeps the larger one. Unit of ACC: 2^-18 of the ESP-SDR scale, X = FFT(sample * 8
// * Hann) / n.
static void fft_add(const uint32_t *raw, int lg, int peak, int mi, int mq) {
    int n = 1 << lg, m = lg & 1 ? 8 : 4, s = room(first(raw, lg, mi, mq)), e = s;
    uint32_t mx;
    for (; m < n / 4; m *= 4) {
        switch (s) {
        case 0:
            mx = mid(n, m, 0);
            break;
        case 1:
            mx = mid(n, m, 1);
            break;
        case 2:
            mx = mid(n, m, 2);
            break;
        default:
            mx = mid(n, m, 3);
        }
        e += s = room(mx);
    }
    switch (s) {
    case 0:
        last(n, 0);
        break;
    case 1:
        last(n, 1);
        break;
    case 2:
        last(n, 2);
        break;
    default:
        last(n, 3);
    }
    power(n, 1u << (2 * (e + 2 - lg) + 18), peak);
}

// Largest |I| or |Q| and the mean, from every fourth sample.
static uint32_t fft_scan(const uint32_t *raw, int n, int *mi, int *mq) {
    int a = 0, b = 0, hi = 0, lo = 0;
    for (int i = 0; i < n; i += 4) {
        int x = I13(raw[i]), y = Q13(raw[i]);
        a += x;
        b += y;
        if (x > hi)
            hi = x;
        if (x < lo)
            lo = x;
        if (y > hi)
            hi = y;
        if (y < lo)
            lo = y;
    }
    *mi = a / (n / 4);
    *mq = b / (n / 4);
    return hi > -lo ? hi : -lo;
}

static int log2q8(uint64_t v) {  // 256 * log2(v), v > 0
    uint32_t hi = v >> 32;
    int k = hi ? 63 - __builtin_clz(hi) : 31 - __builtin_clz((uint32_t)v);
    uint32_t f = (k >= 16 ? (uint32_t)(v >> (k - 16)) : (uint32_t)v << (16 - k)) -
                 65536;  // fraction, 16 bits
    return k * 256 + (int)((f + (((f >> 1) * ((65536 - f) >> 1) >> 14) * 22 >> 6)) >>
                           8);  // log2(1 + x) = x + 0.344 x (1 - x)
}

static void fft_result(uint8_t *o, int lg, uint32_t count) {  // 20 log10 of the mean power, 0..255
    int base = 18 * 256 + log2q8(count);
    for (int k = 0; k < 1 << lg; k++) {
        int c = ACC[k] ? ((log2q8(ACC[k]) - base) * 1541 + 32768) >> 16 : 0;
        o[k] = c < 0 ? 0 : c > 255 ? 255 : c;
        ACC[k] = 0;
    }
}

static void fft_clear(void) {
    for (int k = 0; k < 2048; k++)
        ACC[k] = 0;
}
