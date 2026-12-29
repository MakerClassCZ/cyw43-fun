// Somebody who moves changes the reflections, and so the strength of the subcarriers relative to each
// other. Noise does too, but it differs from one response to the next while a movement does not. So
// neighboring responses are multiplied, and the noise averages out
#include <stdlib.h>
#include <string.h>
#include "motion.h"

enum { ONE = 4096 };  // the mean strength

static int16_t ring[MOTION_WINDOW][MOTION_BANDS];
static int16_t last[MOTION_BANDS], before[MOTION_BANDS];
static uint32_t at, filled, seen;

static uint32_t root(uint64_t v) {
    uint32_t r = 0;
    for (uint32_t b = 1u << 31; b; b >>= 1)
        if ((uint64_t)(r | b) * (r | b) <= v)
            r |= b;
    return r;
}

void motion_reset(void) {
    at = filled = seen = 0;
}

// Another transmitter disturbs a single response: it differs from both neighbors by much more than
// they differ from each other
static bool disturbed(const int16_t *a, const int16_t *b, const int16_t *c) {
    int off = 0, apart = 0;
    for (int k = 0; k < MOTION_BANDS; k++) {
        int d = abs(b[k] - (a[k] + c[k]) / 2), e = abs(a[k] - c[k]);
        off = d > off ? d : off;
        apart = e > apart ? e : apart;
    }
    return off > ONE / 5 + apart * 3 / 2;
}

bool motion_add(const int16_t h[104], uint32_t *change) {
    uint32_t s[MOTION_BANDS], sum = 0;
    int16_t now[MOTION_BANDS];
    for (int k = 0; k < MOTION_BANDS; k++) {
        const int16_t *p = h + 4 * k;
        s[k] = root(p[0] * p[0] + p[1] * p[1]) + root(p[2] * p[2] + p[3] * p[3]);
        sum += s[k];
    }
    if (!sum)
        return false;
    for (int k = 0; k < MOTION_BANDS; k++) {
        uint32_t v = s[k] * MOTION_BANDS * (uint64_t)ONE / sum;
        now[k] = v < 32767 ? v : 32767;
    }
    // The one before this can be judged now
    if (seen >= 2 && !disturbed(before, last, now)) {
        memcpy(ring[at], last, sizeof last);
        at = (at + 1) % MOTION_WINDOW;
        filled += filled < MOTION_WINDOW;
    }
    memcpy(before, last, sizeof last);
    memcpy(last, now, sizeof now);
    seen += seen < 2;
    if (filled < MOTION_WINDOW)
        return false;

    int64_t total = 0;
    for (int k = 0; k < MOTION_BANDS; k++) {
        int32_t mean = 0;
        for (int i = 0; i < MOTION_WINDOW; i++)
            mean += ring[i][k];
        mean /= MOTION_WINDOW;
        int32_t old = ring[at][k] - mean;  // at: the oldest one
        for (int i = 1; i < MOTION_WINDOW; i++) {
            int32_t d = ring[(at + i) % MOTION_WINDOW][k] - mean;
            total += (int64_t)d * old;
            old = d;
        }
    }
    total /= (MOTION_WINDOW - 1) * MOTION_BANDS;
    *change = total > 0 ? root(total) * 10000 / ONE : 0;
    return true;
}
