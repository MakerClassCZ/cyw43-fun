#include "espnow.h"
#include <string.h>
#include "hardware/sync.h"
#include "pico/cyw43_arch.h"
#include "pico/rand.h"

enum {
    // cyw43_ioctl() takes the number of the command * 2, + 1 to set
    GET_CHANNEL = 29 * 2,
    SET_CHANNEL = 30 * 2 + 1,
    SET_VARIABLE = 263 * 2 + 1,

    EVENT_SENT = 60,
    EVENT_RECEIVED = 75,
    STATUS_NO_ACK = 5,

    // An ESP-NOW message is an "action frame": 127, the maker (3), 4 random bytes, and an element
    // with its number, length, the maker again, type and version
    HEAD = 15,
    WAITING = 8,
};

const uint8_t espnow_all[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
volatile uint32_t espnow_lost;

static const uint8_t maker[3] = {0x18, 0xfe, 0x34};
static espnow_t queue[WAITING];
static volatile uint32_t in, out;
static uint32_t channel, number;
static volatile uint32_t sent;  // the number of the message that has ended
static volatile int sent_status;

// What the firmware adds before the data of an event. Numbers have the first byte highest
typedef struct {
    uint8_t version[2], flags[2], type[4], status[4], reason[4], auth[4], bytes[4], from[6];
    uint8_t interface[18];
} event_t;

typedef struct {  // and before a frame it has received
    uint8_t version[2], channel[2], dbm[4], time[4], rate[4], frame[];
} received_t;

static uint32_t big(const uint8_t b[4]) {
    return b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
}

static void received(const event_t *e, const received_t *r, uint32_t bytes) {
    const uint8_t *f = r->frame;
    if (bytes < sizeof *r + HEAD)
        return;
    bytes -= sizeof *r;
    uint32_t n = f[9] - 5u;
    if (f[0] != 127 || memcmp(f + 1, maker, 3) || f[8] != 221 || memcmp(f + 10, maker, 3) ||
        f[13] != 4 || f[9] < 5 || n > bytes - HEAD)
        return;
    if (in - out == WAITING) {
        espnow_lost++;
        return;
    }
    espnow_t *m = &queue[in % WAITING];
    memcpy(m->from, e->from, 6);
    m->dbm = big(r->dbm);
    m->bytes = n;
    m->proven = false;
    memcpy(m->data, f + HEAD, n);
    __dmb();
    in++;
}

// Every event of the firmware comes through here, in an interrupt. The driver has turned type and
// status round already
void __real_cyw43_cb_process_async_event(void *self, const cyw43_async_event_t *ev);
void __wrap_cyw43_cb_process_async_event(void *self, const cyw43_async_event_t *ev) {
    const event_t *e = (const event_t *)ev;
    const uint8_t *data = (const uint8_t *)(e + 1);
    if (ev->event_type == EVENT_RECEIVED)
        received(e, (const received_t *)data, big(e->bytes));
    else if (ev->event_type == EVENT_SENT) {
        uint32_t n;
        memcpy(&n, data, 4);
        sent_status = ev->status;
        __dmb();
        sent = n;
    }
    __real_cyw43_cb_process_async_event(self, ev);
}

uint32_t espnow_start(uint32_t c) {
    uint8_t mpc[8] = "mpc";  // 0 = the radio stays on without a network
    cyw43_ioctl(&cyw43_state, SET_VARIABLE, sizeof mpc, mpc, CYW43_ITF_STA);
    cyw43_wifi_pm(&cyw43_state, CYW43_NO_POWERSAVE_MODE);
    if (c)
        cyw43_ioctl(&cyw43_state, SET_CHANNEL, 4, (uint8_t *)&c, CYW43_ITF_STA);
    uint32_t now[3] = {0};
    cyw43_ioctl(&cyw43_state, GET_CHANNEL, sizeof now, (uint8_t *)now, CYW43_ITF_STA);
    return channel = now[0];
}

int espnow_send(const uint8_t to[6], const void *data, uint32_t bytes) {
    static struct {
        char name[9];
        uint8_t channel[4], stay_ms[4], bssid[6], unused[2];
        uint8_t to[6], bytes[2], number[4];
        uint8_t frame[HEAD + ESPNOW_MOST];
    } a = {.name = "actframe", .stay_ms = {20}, .bssid = {255, 255, 255, 255, 255, 255}};
    if (bytes > ESPNOW_MOST)
        return ESPNOW_BAD;
    uint32_t random = get_rand_32(), n = ++number;
    uint16_t all = HEAD + bytes;
    memcpy(a.channel, &channel, 4);
    memcpy(a.to, to, 6);
    memcpy(a.bytes, &all, 2);
    memcpy(a.number, &n, 4);
    a.frame[0] = 127;
    memcpy(a.frame + 1, maker, 3);
    memcpy(a.frame + 4, &random, 4);
    a.frame[8] = 221, a.frame[9] = 5 + bytes;
    memcpy(a.frame + 10, maker, 3);
    a.frame[13] = 4, a.frame[14] = 1;
    memcpy(a.frame + HEAD, data, bytes);
    if (cyw43_ioctl(&cyw43_state, SET_VARIABLE, sizeof a, (uint8_t *)&a, CYW43_ITF_STA))
        return ESPNOW_BAD;
    absolute_time_t end = make_timeout_time_ms(500);
    while (sent != n)  // one at a time: a queue full of messages to nobody would block the others
        if (time_reached(end))
            return ESPNOW_TIMEOUT;
    if (sent_status == STATUS_NO_ACK)
        return to[0] & 1 ? ESPNOW_OK : ESPNOW_NO_ACK;  // of a message to many nobody expects one
    return sent_status ? ESPNOW_BAD : ESPNOW_OK;
}

bool espnow_receive(espnow_t *m) {
    if (in == out)
        return false;
    __dmb();
    *m = queue[out % WAITING];
    __dmb();
    out++;
    return true;
}
