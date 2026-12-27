#include "wifi.h"
#include <stdio.h>
#include <string.h>
#include "cyw/host.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "wpa.h"

enum { HEAD = 24, SNAP = 6, CHANNELS = 13, POWER = 10 };  // the last in dBm
enum { BEACON = 0x80, AUTH = 0xb0, ASK = 0x00, ASKED = 0x10, BYE = 0xa0, OUT = 0xc0, DATA = 0x08 };
enum { TO_NET = 1, FROM_NET = 2, MORE = 4, HIDDEN = 0x40 };  // in the second byte of a frame
enum { NAME = 0, CHANNEL = 3, RSN = 48 };          // parts of a beacon

static const uint8_t none[6], snap[SNAP] = {0xaa, 0xaa, 3};
static const uint8_t aes[4] = {0, 0x0f, 0xac, 4}, psk[4] = {0, 0x0f, 0xac, 2};
// What we want: WPA2, everything with AES, a password
static const uint8_t rsn[22] = {RSN, 20,   1,    0, 0, 0x0f, 0xac, 4, 1,    0,    0,
                                0x0f, 0xac, 4, 1, 0, 0,    0x0f, 0xac, 2};

struct netif wifi_if;
int wifi_channel, wifi_dbm;
static enum { OFF, SEARCH, WAIT_AUTH, WAIT_JOIN, WAIT_KEYS, UP } state;
static uint32_t since, last_beacon;  // us
static uint64_t last_clock;          // of the access point, in its beacons
static char name[33];
static uint8_t me[6], home[6];  // home: the address of the access point
static uint8_t key_number;      // of the key the chip has
static bool told;               // that the network is there, but not for us

static void go(int s) {
    state = s, since = time_us_32();
}

// ---- sending -----------------------------------------------------------------------------------

static uint8_t *frame(uint8_t type) {  // to the access point
    static uint8_t f[WMAC_MOST];
    memset(f, 0, HEAD);
    f[0] = type;
    memcpy(f + 4, home, 6), memcpy(f + 10, me, 6), memcpy(f + 16, home, 6);
    return f;
}

static bool send(uint8_t *f, uint32_t bytes, bool fast) {
    static uint16_t number;
    int times;
    f[2] = 0x3a, f[3] = 1;  // how long the acknowledgement takes after it, us
    number += 16, memcpy(f + 22, &number, 2);
    cyw_check(wmac_send(f, bytes, fast, &times));
    return times;
}

static bool send_data(const uint8_t to[6], const uint8_t *content, uint32_t n, bool encrypt,
                      bool fast) {
    uint8_t *f = frame(DATA);
    f[1] = TO_NET;
    memcpy(f + 16, to, 6);
    memcpy(f + HEAD + (encrypt ? CCMP_HEAD : 0), content, n);
    return send(f, encrypt ? wpa_seal(f, n) : HEAD + n, fast);
}

// ---- joining -----------------------------------------------------------------------------------

static void search(void) {
    netif_set_link_down(&wifi_if);
    dhcp_stop(&wifi_if);
    netif_set_addr(&wifi_if, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4);
    memset(home, 0, 6);
    cyw_check(wmac_join(none));
    wifi_channel = 0, wifi_dbm = -128, told = false;
    go(SEARCH);
}

static void ask_to_join(void) {
    uint8_t *f = frame(ASK), *p = f + HEAD;
    static const uint8_t rates[] = {1,  8,  0x82, 0x84, 0x8b, 0x96, 12,  // 1, 2, 5.5, 11, 6
                                    18, 24, 36,   50,   1,    48};       // 9, 12, 18, 24 Mb/s
    *p++ = 0x11, *p++ = 4;  // encrypted, short slots
    *p++ = 10, *p++ = 0;
    *p++ = NAME, *p++ = strlen(name);
    memcpy(p, name, strlen(name)), p += strlen(name);
    memcpy(p, rates, sizeof rates), p += sizeof rates;
    memcpy(p, rsn, sizeof rsn), p += sizeof rsn;
    wpa_begin(home, me, rsn);
    go(WAIT_JOIN);
    send(f, p - f, false);
}

static void about_keys(const uint8_t *in, uint32_t bytes) {
    static uint8_t out[SNAP + 2 + 256] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e};
    bool new_keys;
    int n = wpa_message(in, bytes, out + SNAP + 2, &new_keys);
    if (!n)
        return;
    send_data(home, out, SNAP + 2 + n, wpa_ready, false);
    if (new_keys) {
        wpa_install();
        key_number = key_number % 255 + 1;
        cyw_check(wmac_key(wpa_key(), key_number));
    }
    if (new_keys && state == WAIT_KEYS) {
        go(UP);
        printf("joined on channel %d, %d dBm\n", wifi_channel, wifi_dbm);
        netif_set_link_up(&wifi_if);
        dhcp_start(&wifi_if);
    }
}

// Does the network take what we want? It may offer more. The frames to everybody have to use AES,
// too, and it must not insist on protected management frames
static bool fits(const uint8_t *p, uint32_t n) {
    if (n < 8 || memcmp(p + 2, aes, 4))
        return false;
    uint32_t at = 6;
    for (int k = 0; k < 2; k++) {
        if (at + 2 > n)
            return false;
        uint32_t count = p[at] | p[at + 1] << 8;
        bool ok = false;
        at += 2;
        if (count > 8 || at + 4 * count > n)
            return false;
        for (; count; count--, at += 4)
            ok |= !memcmp(p + at, k ? psk : aes, 4);
        if (!ok)
            return false;
    }
    return at + 2 > n || !(p[at] & 0x40);
}

static void beacon(const wmac_frame_t *m) {
    const uint8_t *p = m->data + HEAD + 12, *end = m->data + m->bytes;
    bool ours = false, ok = false;
    int channel = 0;
    uint64_t clock;
    memcpy(&clock, m->data + HEAD, 8);
    if (state != SEARCH && memcmp(m->data + 10, home, 6))  // still from the search
        return;
    bool anew = state == UP && clock < last_clock;
    last_beacon = time_us_32(), last_clock = clock;
    static int short_slots = -1;
    int now = m->data[HEAD + 11] >> 2 & 1;
    if (state != SEARCH && now != short_slots)
        cyw_check(wmac_slot(short_slots = now));
    if (anew) {  // it does not know us any more
        printf("the access point has started again\n");
        search();
    }
    if (state != SEARCH)
        return;
    for (; p + 2 <= end && p + 2 + p[1] <= end; p += 2 + p[1])
        if (p[0] == NAME)
            ours = p[1] == strlen(name) && !memcmp(p + 2, name, p[1]);
        else if (p[0] == CHANNEL && p[1] == 1)
            channel = p[2];
        else if (p[0] == RSN)
            ok = fits(p + 2, p[1]);
    if (!ours || channel < 1 || channel > CHANNELS)
        return;
    if (!ok && !told)
        told = true, printf("the network is there, but not with WPA2, AES and a password\n");
    if (ok && m->dbm > wifi_dbm)
        wifi_dbm = m->dbm, wifi_channel = channel, memcpy(home, m->data + 10, 6);
}

static void step(void) {
    static uint32_t looked;
    static int channel;
    uint32_t us = time_us_32() - since;
    int e;
    if (state == SEARCH && time_us_32() - looked > 150000) {
        looked = time_us_32();
        bool all = channel == CHANNELS;
        channel = all ? 1 : channel + 1;
        if (all && wifi_channel) {
            cyw_check(wmac_tune(wifi_channel, &e)), cyw_check(e);
            cyw_check(wmac_join(home));
            uint8_t *f = frame(AUTH);
            memset(f + HEAD, 0, 6), f[HEAD + 2] = 1;  // open, first message
            go(WAIT_AUTH), last_clock = 0;
            send(f, HEAD + 6, false);
        } else
            cyw_check(wmac_tune(channel, &e)), cyw_check(e);
    } else if ((state == WAIT_AUTH || state == WAIT_JOIN) && us > 500000) {
        printf("no answer\n");
        search();
    } else if (state == WAIT_KEYS && us > 3000000) {
        printf("no keys, is the password right?\n");
        search();
    } else if (state == UP && time_us_32() - last_beacon > 5000000) {
        printf("the network is gone\n");
        search();
    }
}

// ---- receiving ---------------------------------------------------------------------------------

static void got_data(wmac_frame_t *m) {
    uint8_t *f = m->data, *p = f + HEAD;
    bool hidden = f[1] & HIDDEN;
    int n = m->bytes - HEAD;
    if ((f[1] & 3) != FROM_NET || f[1] & MORE || f[22] & 15)  // pieces of a frame are not put together
        return;
    if (m->opened && m->opened != key_number)  // it waited while the key was changed
        return;
    if (hidden)
        n = wpa_open(f, m->bytes, m->opened), p += CCMP_HEAD;
    if (n < SNAP + 2 || memcmp(p, snap, SNAP))
        return;
    if (p[6] == 0x88 && p[7] == 0x8e) {
        if (!(f[4] & 1) && (hidden || !wpa_ready))
            about_keys(p + SNAP + 2, n - SNAP - 2);
        return;
    }
    if (state != UP || !hidden)
        return;
    struct pbuf *b = pbuf_alloc(PBUF_RAW, 12 + n - SNAP, PBUF_POOL);
    if (!b)
        return;
    pbuf_take_at(b, f + 4, 6, 0);   // to
    pbuf_take_at(b, f + 16, 6, 6);  // from
    pbuf_take_at(b, p + SNAP, n - SNAP, 12);
    if (wifi_if.input(b, &wifi_if))
        pbuf_free(b);
}

static void got(wmac_frame_t *m) {
    const uint8_t *f = m->data, *p = f + HEAD;
    if (state == OFF)
        return;
    if (f[0] == BEACON)
        beacon(m);
    else if (f[0] == AUTH && state == WAIT_AUTH && m->bytes >= HEAD + 6) {
        if (p[2] == 2 && !p[4] && !p[5])
            ask_to_join();
    } else if (f[0] == ASKED && state == WAIT_JOIN && m->bytes >= HEAD + 6) {
        if (!p[2] && !p[3])
            go(WAIT_KEYS);
        else
            printf("refused, status %d\n", p[2] | p[3] << 8);
    } else if ((f[0] == OUT || f[0] == BYE) && state > SEARCH) {
        printf("thrown out, reason %d\n", p[0] | p[1] << 8);
        search();
    } else if ((f[0] & 0xcf) == DATA && state >= WAIT_KEYS)
        got_data(m);
}

// ---- lwIP --------------------------------------------------------------------------------------

static err_t output(struct netif *n, struct pbuf *b) {
    static uint8_t content[SNAP + 1502] = {0xaa, 0xaa, 3};
    uint8_t to[6];
    if (state != UP || b->tot_len < 14 || b->tot_len > 1514)
        return ERR_IF;
    pbuf_copy_partial(b, to, 6, 0);
    pbuf_copy_partial(b, content + SNAP, b->tot_len - 12, 12);  // from the type on
    return send_data(to, content, SNAP + b->tot_len - 12, true, true) ? ERR_OK : ERR_TIMEOUT;
}

static err_t begin(struct netif *n) {
    n->name[0] = 'w', n->name[1] = 'l', n->hostname = "pico";
    n->mtu = 1500, n->hwaddr_len = 6;
    memcpy(n->hwaddr, me, 6);
    n->output = etharp_output, n->linkoutput = output;
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    return ERR_OK;
}

uint32_t sys_now(void) {
    return to_ms_since_boot(get_absolute_time());
}

void wifi_begin(void) {
    pico_unique_board_id_t u;
    int e;
    pico_get_unique_board_id(&u);
    memcpy(me, u.id + 2, 6), me[0] = (me[0] & 0xfc) | 2;  // an address nobody else has
    cyw_check(cyw_run(&wmac));
    cyw_check(wmac_start(me, POWER, &e)), cyw_check(e);
    lwip_init();
    netif_add(&wifi_if, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, begin, ethernet_input);
    netif_set_default(&wifi_if), netif_set_up(&wifi_if);
}

void wifi_leave(void) {
    if (state > SEARCH) {
        uint8_t *f = frame(BYE);
        f[HEAD] = 8, f[HEAD + 1] = 0;
        send(f, HEAD + 2, false);
    }
    search();
    go(OFF);
}

void wifi_join(const char *n, const char *password) {
    wifi_leave();
    strncpy(name, n, sizeof name - 1);
    wpa_password(name, password);
    go(SEARCH);
}

bool wifi_up(void) {
    return state == UP && !ip4_addr_isany(netif_ip4_addr(&wifi_if));
}

void wifi_poll(void) {
    static wmac_frame_t m;
    while (wmac_pop_frames(&m, 1) > 0)
        got(&m);
    cyw_print_log();
    sys_check_timeouts();
    step();
}
