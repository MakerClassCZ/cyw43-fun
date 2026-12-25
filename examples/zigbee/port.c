// What avr-zigbee wants from a board, see its zb_platform.h
#include "port.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "zb_platform.h"
#include "zigbee_radio.h"  // made from ../ieee802154/radio.c

enum {
    FLOOR = -95,  // dBm of the noise: a guess from the bandwidth, not measured
    POWER = 10    // dBm, about
};

// ---- radio -------------------------------------------------------------------------------------

static uint32_t channel = 11, only;
static bool wrong_channel, everything = true;
static uint16_t pan = 0xffff, address = 0xfffe;
static uint8_t long_address[8];

static struct {
    uint32_t sent, no_answer, busy, heard, restarts;
} count;

static int write_settings(void) {
    int e = zigbee_radio_write_my_pan(pan);
    if (!e)
        e = zigbee_radio_write_my_addr(address);
    if (!e)
        e = zigbee_radio_write_my_long(0, 8, long_address);
    if (!e)
        e = zigbee_radio_write_ack_on(!everything);
    return e;
}

void port_start(void) {
    while (true) {
        int result = 0, e = cyw_wifi_set_mhz(160);
        if (!e)
            e = cyw_up();
        if (!e)
            e = cyw_run(&zigbee_radio);
        if (!e)
            e = zigbee_radio_start(channel, POWER, &result);
        if (!e)
            e = result;
        if (!e)
            e = write_settings();
        if (!e)
            return;
        printf("radio: %s\n", cyw_strerror(e));
        cyw_print_log();
        sleep_ms(500);
    }
}

static void check(int e) {
    if (e) {
        count.restarts++;
        printf("radio: %s, it starts again\n", cyw_strerror(e));
        cyw_print_log();
        port_start();
    }
}

void port_only(uint32_t c) {
    only = c;
}

void zb_plat_set_channel(uint8_t c) {
    wrong_channel = only && c != only;
    if (wrong_channel || c == channel)
        return;
    int result = 0;
    channel = c;
    int e = zigbee_radio_tune(c, &result);
    check(e ? e : result);
}

void zb_plat_set_promisc(bool on) {
    everything = on;
    check(write_settings());
}

void zb_plat_set_addr(uint16_t p, uint16_t a, const uint8_t ieee[8]) {
    pan = p, address = a;
    memcpy(long_address, ieee, 8);
    check(write_settings());
}

zb_tx_status_t zb_plat_tx(const uint8_t *frame, uint8_t bytes) {
    uint8_t f[128] = {bytes + 2};  // the chip adds the checksum
    bool wants_answer = frame[0] & 0x20;
    sent_t r;
    if (wrong_channel || bytes > 125)
        return ZB_TX_ERROR;
    memcpy(f + 1, frame, bytes);
    int e = zigbee_radio_send(f, wants_answer ? 4 : 1, true, &r);
    if (e) {
        check(e);
        return ZB_TX_ERROR;
    }
    count.sent++;
    if (r.failed) {
        count.busy++;
        return ZB_TX_BUSY;
    }
    if (!wants_answer)
        return ZB_TX_OK;
    if (!r.ok) {
        count.no_answer++;
        return ZB_TX_NO_ACK;
    }
    return r.answer[1] & 0x10 ? ZB_TX_OK_PENDING : ZB_TX_OK;
}

// The chip hands over all frames, it only answers those for us
static bool for_us(const uint8_t *frame) {
    uint32_t kind = frame[1] >> 2 & 3;  // of the address: 0 none, 2 short, 3 long
    uint16_t p = frame[3] | frame[4] << 8, a = frame[5] | frame[6] << 8;
    if (everything || !kind)
        return true;
    if (p != pan && p != 0xffff)
        return false;
    return kind == 2 ? a == address || a >= 0xfff8 : !memcmp(frame + 5, long_address, 8);
}

bool zb_plat_rx(zb_rx_frame_t *f) {
    static heard_t h;
    int k = zigbee_radio_pop_frames(&h, 1);
    if (k < 0)
        check(k);
    if (k < 1 || wrong_channel || h.data[0] < 5 || !for_us(h.data + 1))
        return false;
    count.heard++;
    f->psdu = h.data + 1;
    f->len = h.data[0] - 2;
    f->rssi =
        h.level > h.noise ? FLOOR + (int)(10 * log10f((float)h.level / h.noise) + .5f) : FLOOR;
    f->lqi = f->rssi < -90 ? 0 : f->rssi > -40 ? 255 : (f->rssi + 90) * 5;
    return true;
}

void zb_plat_rx_done(void) {}

void port_print(void) {
    count_t n;
    printf("sent %lu, no answer %lu, channel busy %lu, received %lu, radio started again %lu\n",
           count.sent, count.no_answer, count.busy, count.heard, count.restarts);
    int e = zigbee_radio_read_n(&n);
    check(e);
    if (!e)
        printf("chip: good %lu, bad %lu, answered %lu\n", n.good, n.bad, n.acks);
}

// ---- time and chance ---------------------------------------------------------------------------

uint32_t zb_plat_ms(void) {
    return time_us_64() / 1000;
}

uint8_t zb_plat_rand(void) {  // for sequence numbers; the keys come from the coordinator
    return get_rand_32();
}

// ---- flash -------------------------------------------------------------------------------------

// One sector, below those of examples/thread
#define PLACE (PICO_FLASH_SIZE_BYTES - 6 * FLASH_SECTOR_SIZE)
#define MARK  0x5a42a002

static struct {
    uint32_t mark, counter;
    uint8_t network[4 * FLASH_PAGE_SIZE - 8];
} keep;

static void load(void) {
    if (keep.mark == MARK)
        return;
    memcpy(&keep, (const void *)(XIP_BASE + PLACE), sizeof keep);
    if (keep.mark != MARK) {
        memset(&keep, 0, sizeof keep);
        keep.mark = MARK;
    }
}

// No interrupts, as their code is in the flash too. The second core must not run
static void save(void) {
    if (!memcmp(&keep, (const void *)(XIP_BASE + PLACE), sizeof keep))
        return;
    uint32_t was = save_and_disable_interrupts();
    flash_range_erase(PLACE, FLASH_SECTOR_SIZE);
    flash_range_program(PLACE, (const uint8_t *)&keep, sizeof keep);
    restore_interrupts(was);
}

uint32_t port_counter(void) {
    load();
    return keep.counter;
}

void zb_plat_persist_fc(uint32_t limit) {
    load();
    keep.counter = limit;
    save();
}

void zb_plat_nv_read(uint16_t at, void *to, uint16_t n) {
    load();
    hard_assert(at + n <= sizeof keep.network);
    memcpy(to, keep.network + at, n);
}

void zb_plat_nv_write(uint16_t at, const void *from, uint16_t n) {
    load();
    hard_assert(at + n <= sizeof keep.network);
    if (!at && n == 2)  // the stack forgets a network by clearing its mark; the keys have to go too
        memset(keep.network, 0, sizeof keep.network);
    memcpy(keep.network + at, from, n);
    save();
}
