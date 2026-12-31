// SPDX-License-Identifier: MIT
#include "elrs.h"
#include <string.h>

// Slots without a packet: 3 s at 250 Hz, 1.6 s if the hop order is not known yet; largest weight
enum { GIVE_UP = 750, GIVE_UP_HUNT = 400, NEVER = 40 };

static uint32_t checksum(const uint8_t p[8], const uint8_t id[3], uint32_t slot) {
    uint32_t c = ((id[1] << 8 | id[2]) ^ 3) & 0x3fff;
    for (int i = 0; i < 7; i++) {
        c ^= (i ? p[i] : (p[0] & 3) | slot << 2) << 6;
        for (int b = 0; b < 8; b++)
            c = (c << 1 ^ (c & 0x2000 ? 0x2e57 : 0)) & 0x3fff;
    }
    return c;
}

bool elrs_check(const uint8_t p[8], const uint8_t id[3], uint32_t slot) {
    return checksum(p, id, slot) == ((uint32_t)(p[0] >> 2) << 8 | p[7]);
}

void elrs_seal(uint8_t p[8], const uint8_t id[3], uint32_t slot) {
    uint32_t c = checksum(p, id, slot);
    p[0] = (p[0] & 3) | c >> 8 << 2;
    p[7] = c;
}

void elrs_make_order(const uint8_t id[4], uint8_t order[ELRS_PLACES]) {
    uint32_t x = ((uint32_t)id[0] << 24 | id[1] << 16 | id[2] << 8 | id[3]) ^ 3;
    for (int k = 0; k < ELRS_PLACES; k++) {
        int c = k % ELRS_CHANNELS;
        order[k] = c == 0 ? ELRS_SYNC_CHANNEL : c == ELRS_SYNC_CHANNEL ? 0 : c;
    }
    for (int k = 0; k < ELRS_PLACES; k++) {
        if (k % ELRS_CHANNELS == 0)
            continue;
        x = (214013 * x + 2531011) & 0x7fffffff;
        int other = k / ELRS_CHANNELS * ELRS_CHANNELS + 1 + (x >> 16) % (ELRS_CHANNELS - 1);
        uint8_t was = order[k];
        order[k] = order[other], order[other] = was;
    }
}

void elrs_wait(elrs_t *e) {
    e->state = ELRS_WAIT;
    e->channel = ELRS_SYNC_CHANNEL;
}

static bool read_sync(const uint8_t p[8], uint8_t id[3]) {
    if ((p[0] & 3) != 2 || p[1] >= ELRS_PLACES || p[3] >> 4 != ELRS_RATE_250)
        return false;
    id[0] = p[4], id[1] = p[5];
    for (int k = 0; k < 64; k++) {  // Model Match hides 6 bits, the checksum has the real ones
        id[2] = p[6] ^ k;
        if (elrs_check(p, id, 0))
            return true;
    }
    return false;
}

static void take_sync(elrs_t *e, const uint8_t p[8]) {
    e->place = p[1];
    e->n = p[2];
    e->hybrid = p[3] & 1;
    e->ratio = p[3] >> 1 & 7;
    e->syncs++;
}

bool elrs_sync(elrs_t *e, const uint8_t p[8], uint32_t time, uint32_t period) {
    uint8_t id[3];
    if (!read_sync(p, id))
        return false;
    if (!e->have_orders || memcmp(id, e->id, 3)) {
        memcpy(e->id, id, 3);
        for (int k = 0; k < ELRS_ORDERS; k++) {
            elrs_make_order((uint8_t[4]){k, id[0], id[1], id[2]}, e->order[k]);
            e->weight[k] = 0;
        }
        e->have_orders = true;
        memset(&e->sticks, 0, sizeof e->sticks);
    }
    take_sync(e, p);
    e->time = time;
    e->period = period;
    e->heard = true;
    e->elsewhere = 0;
    e->missing = 0;
    e->packets = e->expected = 1;
    memset(e->last, 0, sizeof e->last);
    e->last[0] = 1;
    e->state = ELRS_HUNT;
    return true;
}

static void lighter(elrs_t *e) {  // the best order has weight 0
    uint32_t least = NEVER;
    for (int k = 0; k < ELRS_ORDERS; k++)
        least = e->weight[k] < least ? e->weight[k] : least;
    for (int k = 0; k < ELRS_ORDERS; k++)
        e->weight[k] -= least;
}

// An order of weight w is 2^-w times as likely as the best one
static void judge(elrs_t *e, bool here, uint32_t more) {
    for (int k = 0; k < ELRS_ORDERS; k++)
        if ((e->order[k][e->place] == e->channel) == here)
            e->weight[k] = e->weight[k] + more > NEVER ? NEVER : e->weight[k] + more;
    lighter(e);
}

static void first_heard(elrs_t *e) {  // in this place
    e->heard = true;
    if (e->channel != ELRS_SYNC_CHANNEL) {
        e->elsewhere++;
        judge(e, false, 8);
        return;
    }
    // Every order has this channel in the same places. If hardly anything came in between, the
    // order is wrong
    if (e->state == ELRS_FOLLOW && e->elsewhere < 8)
        memset(e->weight, 0, sizeof e->weight);
    e->elsewhere = 0;
}

static void choose_channel(elrs_t *e) {
    static uint32_t likely[ELRS_CHANNELS];
    memset(likely, 0, sizeof likely);
    for (int k = 0; k < ELRS_ORDERS; k++) {
        uint32_t v = e->weight[k] < 20 ? 1u << (20 - e->weight[k]) : 0;
        likely[e->order[k][e->place]] += v;
    }
    e->channel = 0;
    for (int c = 1; c < ELRS_CHANNELS; c++)
        if (likely[c] > likely[e->channel])
            e->channel = c;
    uint32_t sure = 0;
    for (int k = 0; k < ELRS_ORDERS; k++)
        sure += e->weight[k] < 8;
    e->state = sure == 1 ? ELRS_FOLLOW : ELRS_HUNT;
}

void elrs_next(elrs_t *e) {
    do {
        e->time += e->period;
        if (++e->n % 4 == 0) {
            // Two or three packets missing in a row hardly ever happens by accident
            if (e->state == ELRS_HUNT && !e->heard)
                judge(e, true, 5);
            e->place = (e->place + 1) % ELRS_PLACES;
            e->heard = false;
            choose_channel(e);
        }
    } while (e->ratio && e->n % (256 >> e->ratio) == 0);
}

bool elrs_late(const elrs_t *e) {
    return e->ratio && e->n % (256 >> e->ratio) == 1;
}

static void read_sticks(elrs_t *e, const uint8_t p[8]) {
    elrs_sticks_t *s = &e->sticks;
    uint64_t v = 0;
    for (int i = 5; i; i--)
        v = v << 8 | p[i];
    for (int i = 0; i < 4; i++)
        s->channel[i] = v >> 10 * i & 1023;
    s->channel[4] = p[6] >> 7;
    s->seen |= 0x1f;
    uint32_t which, value;
    if (e->hybrid) {
        which = p[6] >> 3 & 7, value = p[6] & 7;
        if (which >= 6)
            which = 6, value = (p[6] & 15) * 127 / 15;
        else
            value = value > 5 ? 64 : value * 127 / 5;
    } else {
        which = (e->n % 8 + (e->n / 8) % 2) % 8, value = p[6] & 127;
        if (e->ratio >= 6)
            value = (value & 63) * 127 / 63;
    }
    if (which < 7) {
        s->channel[5 + which] = value;
        s->seen |= 1 << (5 + which);
    }
}

bool elrs_result(elrs_t *e, const uint8_t *p, uint32_t time, elrs_from_t from) {
    uint8_t id[3];
    bool good = false;
    if (p && (p[0] & 3) == 2) {
        good = read_sync(p, id) && !memcmp(id, e->id, 3);
        if (good)  // also if it was started again
            take_sync(e, p);
    } else if (p)
        good = elrs_check(p, e->id, (p[0] & 3) == 0 && !e->hybrid ? e->n % 4 + 1 : 0);
    e->expected++;
    for (int i = 3; i; i--)
        e->last[i] = e->last[i] << 1 | e->last[i - 1] >> 31;
    e->last[0] = e->last[0] << 1 | good;
    if (!good) {
        if (++e->missing > (e->state == ELRS_FOLLOW ? GIVE_UP : GIVE_UP_HUNT))
            elrs_wait(e);
        return false;
    }
    e->packets++;
    e->missing = 0;
    if (!elrs_late(e))
        e->time += (int32_t)(time - e->time) / 2;
    if (!e->heard && from == ELRS_HERE)
        first_heard(e);
    if (from == ELRS_UNSURE)
        e->heard = true;  // counts neither for nor against an order
    if ((p[0] & 3) == 0)
        read_sticks(e, p);
    return true;
}

int elrs_quality(const elrs_t *e) {
    uint32_t n = e->expected < 100 ? e->expected : 100, sum = 0;
    for (uint32_t k = 0; k < n; k++)
        sum += e->last[k / 32] >> k % 32 & 1;
    return n ? sum * 100 / n : 0;
}
