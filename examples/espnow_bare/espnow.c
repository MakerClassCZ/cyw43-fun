// The functions of ../espnow/espnow.h without the firmware of the Wi-Fi chip, see wlan.c
#include "espnow.h"
#include <string.h>
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "wlan.h"  // made from wlan.c
#include "bare.h"

enum { HEAD = 24 + 15, TRIES = 8, DBM = 4 };

const uint8_t espnow_all[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
volatile uint32_t espnow_lost;
static const uint8_t maker[3] = {0x18, 0xfe, 0x34};
static uint8_t me[6];

void espnow_address(uint8_t a[6]) {  // made from the number of the flash, not one of a maker
    pico_unique_board_id_t u;
    pico_get_unique_board_id(&u);
    memcpy(a, u.id + 2, 6);
    a[0] = (a[0] & 0xfc) | 2;
}

bool espnow_key(const uint8_t to[6], const uint8_t pmk[16], const uint8_t lmk[16]) {
    static uint8_t used[WLAN_KEYS][6];
    static const uint8_t none[6];
    int at = -1;
    for (int i = WLAN_KEYS - 1; i >= 0; i--)  // its own place, else a free one
        if (!memcmp(used[i], none, 6) && (at < 0 || memcmp(used[at], to, 6)))
            at = i;
        else if (!memcmp(used[i], to, 6))
            at = i;
    if (at < 0)
        return false;
    wlan_key_t k = {0};
    if (lmk) {
        cyw_check(wlan_block(pmk, lmk, k.key));
        memcpy(k.address, to, 6);
        // Random after every start: a number must not come twice with the same key
        uint64_t first = get_rand_64();
        memcpy(k.first, &first, 6);
        k.first[0] &= 0x7f;  // far from the end
    }
    memcpy(used[at], k.address, 6);
    cyw_check(wlan_key(&k, at));
    return true;
}

uint32_t espnow_start(uint32_t channel) {
    static bool runs;
    int result;
    if (!runs) {
        espnow_address(me);
        cyw_check(cyw_run(&wlan));
        cyw_check(wlan_start(me, channel, DBM, &result));
        runs = true;
    } else
        cyw_check(wlan_tune(channel, &result));
    cyw_check(result);
    return channel;
}

int espnow_send(const uint8_t to[6], const void *data, uint32_t bytes) {
    static uint16_t number;
    static uint8_t f[WLAN_MOST];
    if (bytes > ESPNOW_MOST)
        return ESPNOW_BAD;
    uint32_t random = get_rand_32();
    memset(f, 0, 24);
    f[0] = 0xd0, f[2] = 314 & 255, f[3] = 314 >> 8;  // an action frame, and the time for its answer
    memcpy(f + 4, to, 6);
    memcpy(f + 10, me, 6);
    memset(f + 16, 0xff, 6);
    number += 16;
    memcpy(f + 22, &number, 2);
    f[24] = 127;
    memcpy(f + 25, maker, 3);
    memcpy(f + 28, &random, 4);
    f[32] = 221, f[33] = 5 + bytes;
    memcpy(f + 34, maker, 3);
    f[37] = 4, f[38] = 1;
    memcpy(f + HEAD, data, bytes);
    int times;
    if (wlan_send(f, HEAD + bytes, TRIES, &times))
        return ESPNOW_TIMEOUT;
    return times > 0 ? ESPNOW_OK : ESPNOW_NO_ACK;
}

bool espnow_receive(espnow_t *m) {
    static wlan_frame_t r;
    while (wlan_pop_frames(&r, 1) > 0) {
        const uint8_t *f = r.data;
        uint32_t n = f[33] - 5u;
        if (r.bytes < HEAD || memcmp(f + 25, maker, 3) || f[32] != 221 || f[33] < 5 ||
            memcmp(f + 34, maker, 3) || f[37] != 4 || n > r.bytes - HEAD || n > ESPNOW_MOST)
            continue;
        memcpy(m->from, f + 10, 6);
        m->dbm = r.dbm;
        m->proven = r.proven;
        m->bytes = n;
        memcpy(m->data, f + HEAD, n);
        return true;
    }
    uint32_t lost;
    if (!wlan_lost_frames(&lost))
        espnow_lost = lost;
    return false;
}
