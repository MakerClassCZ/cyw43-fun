// SPDX-License-Identifier: MIT
// Own packets on the Bluetooth radio. The firmware runs its LE test of the transmitter or of the
// receiver; what is sent and what was heard are then registers and buffers of the baseband, and the
// Pico reaches them over the bus, one word at a time (a block read stops the bus).
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/bluetooth.h"
#include "cyw/regs.h"
#include "private.h"

enum {
    KIND = 2,  // first byte of the header
    CRC_START = 0x2f9c51,
    ADV_CRC_START = 0x555555,  // of every advertisement
    ADV_ADDRESS = 0x8e89bed6,
    TEST_END = 0x201f,  // HCI commands
    TEST_SEND = 0x201e,
    TEST_LISTEN = 0x201d,
    TEST_ADDRESS = 0x71764129,  // access address of LE test packets
};

static uint32_t mode, at, sent;  // mode: 0 or the test that runs
static uint8_t number, last[252], old[252];
static bool number_set, whiten, adv;  // adv: listens to advertisements
static int index_now;                 // channel index of the whitening, -1 = off
static uint8_t adv_last[37], adv_last_n, adv_last_head;
static int last_n, old_n;  // bytes in last[] and old[], -1 = none

// A baseband register answers late now and then, also with the longer F1 response delay of
// cyw_host.c: 8 % of the reads on a PicoPad. The bus reports it and the next read is good.
static bool lost;  // the bus did not answer at all

void cyw_bt_air_reset(void) {
    mode = adv_last_n = 0;
    lost = false;
}

static uint32_t r(uint32_t reg) {
    for (int i = 0; i < 16; i++) {
        uint32_t v = cyw_r32(CYW_BT_WINDOW + reg);
        if (!cyw_bus_failed())
            return v;
    }
    lost = true;
    return 0;
}

static void w(uint32_t reg, uint32_t v) {
    for (int i = 0; i < 8 && !lost; i++) {
        cyw_w32(CYW_BT_WINDOW + reg, v);
        if (r(reg) == v)
            return;
    }
    lost = true;
}

// BT_LE_SEND cannot be verified: every address there reads as its first word
static void load(const uint32_t *words, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 4)
        cyw_w32(CYW_BT_WINDOW + BT_LE_SEND + i, words[i / 4]);
}

static int result(int e) {
    bool l = lost || cyw_bus_failed();
    lost = false;
    return l ? CYW_E_BUS : e;
}

static int command(uint16_t op, const uint8_t *arg, uint8_t n) {
    uint8_t p[8] = {op, op >> 8, n}, type, e[260];
    memcpy(p + 3, arg, n);
    int k = cyw_hci_send(CYW_HCI_COMMAND, p, 3 + n);
    if (k)
        return k;
    for (uint32_t t = time_us_32(); time_us_32() - t < 1000000;) {
        k = cyw_hci_recv(&type, e, sizeof e);
        if (k < 0)
            return k;
        if (k >= 6 && type == CYW_HCI_EVENT && e[0] == 0x0e && (e[3] | e[4] << 8) == op)
            return e[5] ? CYW_E_NO_START : CYW_OK;
        if (!k)
            sleep_us(200);
    }
    return CYW_E_TIMEOUT;
}

static int start(uint32_t want, uint32_t mhz) {
    if (mhz < 2402 || mhz > 2480 || mhz & 1)
        return CYW_E_RANGE;
    if (cyw_bt_owner != CYW_BT_FIRMWARE)
        return CYW_E_NO_START;
    if (mode == want && at == mhz)
        return CYW_OK;
    int e = cyw_bt_air_stop();
    uint8_t a[3] = {(mhz - 2402) / 2, 37, KIND};
    if (!e)
        e = command(want, a, want == TEST_SEND ? 3 : 1);
    if (e)
        return e;
    // The firmware sets the registers of its test packet a moment after it answers. Before the
    // first test the baseband is off: a write with a read after it blocked the bus then
    for (uint32_t t = time_us_32();
         r(BT_LE_ACCESS_ADDRESS) != TEST_ADDRESS && time_us_32() - t < 50000;)
        ;
    sleep_us(200);
    w(BT_LE_ACCESS_ADDRESS, 0);  // nothing goes out or comes in until the caller has set the rest
    mode = want;
    at = lost ? 0 : mhz;  // on failure, end the test and try again next time
    sent = 37;
    index_now = -1;  // the test command cleared it
    return result(CYW_OK);
}

static int test(uint32_t want, uint32_t mhz, int index) {
    int e = start(want, mhz);
    if (e)
        return e;
    w(BT_LE_ACCESS_ADDRESS, 0);  // nobody hears a packet that is half changed
    if (want == TEST_SEND)
        sleep_us(sent * 8 + 250);
    if (index != index_now) {
        const uint32_t both = BT_LE_CONTROL_WHITEN_SEND_M | BT_LE_CONTROL_WHITEN_HEARD_M;
        if (index >= 0)
            w(BT_LE_WHITEN_INDEX, index);
        uint32_t v = r(BT_LE_CONTROL);
        if (!lost)
            w(BT_LE_CONTROL, index < 0 ? v & ~both : v | both);
        if (!lost)
            index_now = index;
    }
    return result(CYW_OK);
}

static void crc(const uint8_t *d, uint32_t n, uint8_t *to) {  // as it lies in the buffer
    uint32_t s = CRC_START, v = 0;
    uint8_t head[2] = {KIND, n};
    for (uint32_t i = 0; i < n + 2; i++) {
        uint8_t b = i < 2 ? head[i] : d[i - 2];
        for (int k = 0; k < 8; k++, b >>= 1)
            s = (s << 1 & 0xffffff) ^ (((s >> 23 ^ b) & 1) ? 0x65b : 0);
    }
    for (int k = 0; k < 24; k++)
        v |= (s >> k & 1) << (23 - k);
    to[0] = v;
    to[1] = v >> 8;
    to[2] = v >> 16;
}

void cyw_bt_air_whiten(bool on) {
    whiten = on;
}

int cyw_bt_air_send(uint32_t mhz, uint32_t address, const void *data, size_t len) {
    if (len > CYW_BT_AIR_MAX)
        return CYW_E_TOO_BIG;
    int e = test(TEST_SEND, mhz, whiten ? (int)(mhz - 2402) / 2 : -1);
    if (e)
        return e;
    uint32_t b[64] = {0};
    uint8_t *p = (uint8_t *)b;
    p[0] = len;
    if (!number_set)
        number = time_us_32();  // not the same after every start
    number_set = true;
    p[1] = ++number;
    memcpy(p + 2, data, len);
    load(b, len + 2);
    w(BT_LE_HEADER, (len + 2) << 8 | KIND);
    w(BT_LE_CRC_START, CRC_START);
    w(BT_LE_ACCESS_ADDRESS, address);
    sent = len + 2;
    return result(CYW_OK);
}

static int heard(uint8_t *to) {  // length, number, data -> bytes of it, -1 = nothing whole
    for (int i = 0; i < 3; i++) {
        uint32_t b[65], n;
        uint8_t *p = (uint8_t *)b, c[3];
        b[0] = cyw_r32(CYW_BT_WINDOW + BT_LE_HEARD);
        n = p[0];
        if (n > CYW_BT_AIR_MAX)
            return -1;
        uint32_t end = (n + 5) & ~3u;  // the CRC is there
        for (uint32_t k = 4; k <= end; k += 4)
            b[k / 4] = cyw_r32(CYW_BT_WINDOW + BT_LE_HEARD + k);
        crc(p, n + 2, c);
        if (!memcmp(c, p + end, 3)) {
            memcpy(to, p, n + 2);
            return n + 2;
        }
    }
    return -1;
}

int cyw_bt_air_listen(uint32_t mhz, uint32_t address) {
    int e = test(TEST_LISTEN, mhz, whiten ? (int)(mhz - 2402) / 2 : -1);
    if (e)
        return e;
    adv = false;
    w(BT_LE_ACCESS_ADDRESS, address);
    w(BT_LE_CRC_START, CRC_START);
    last_n = old_n = heard(old);  // the buffer keeps the last packet of an earlier listen
    if (old_n > 0)
        memcpy(last, old, old_n);
    return result(CYW_OK);
}

int cyw_bt_air_recv(void *data, size_t size) {
    if (cyw_bt_owner != CYW_BT_FIRMWARE || mode != TEST_LISTEN || adv)
        return CYW_E_NOT_STARTED;
    uint8_t p[252];
    int n = heard(p);
    if (result(CYW_OK))
        return CYW_E_BUS;
    if (n < 0)
        return CYW_E_TIMEOUT;
    if (n == last_n && !memcmp(p, last, n))  // the old one again, or is it on the air right now?
        if (n != old_n || memcmp(p, old, n) || (r(BT_LE_HEADER_NOW) & 0xffff) != (n << 8 | KIND))
            return result(CYW_E_TIMEOUT);
    if ((size_t)n - 2 > size)
        return CYW_E_TOO_BIG;
    memcpy(last, p, n);
    last_n = n;
    old_n = -1;
    memcpy(data, p + 2, n - 2);
    return n - 2;
}

static int adv_index(uint32_t mhz) {
    return mhz == 2402 ? 37 : mhz == 2426 ? 38 : mhz == 2480 ? 39 : -1;
}

int cyw_bt_adv_send(uint32_t mhz, const uint8_t address[6], const void *data, size_t len) {
    if (len > 31)
        return CYW_E_TOO_BIG;
    if (adv_index(mhz) < 0)
        return CYW_E_RANGE;
    int e = test(TEST_SEND, mhz, adv_index(mhz));
    if (e)
        return e;
    uint32_t b[10] = {0};
    uint8_t *p = (uint8_t *)b;
    for (int i = 0; i < 6; i++)
        p[i] = address[5 - i];
    p[5] |= 0xc0;
    memcpy(p + 6, data, len);
    load(b, len + 6);
    w(BT_LE_HEADER, (len + 6) << 8 | 0x42);
    w(BT_LE_CRC_START, ADV_CRC_START);
    w(BT_LE_ACCESS_ADDRESS, ADV_ADDRESS);
    sent = len + 6;
    return result(CYW_OK);
}

int cyw_bt_adv_listen(uint32_t mhz) {
    if (adv_index(mhz) < 0)
        return CYW_E_RANGE;
    int e = test(TEST_LISTEN, mhz, adv_index(mhz));
    if (e)
        return e;
    adv = true;
    w(BT_LE_CRC_START, ADV_CRC_START);
    w(BT_LE_ACCESS_ADDRESS, ADV_ADDRESS);
    return result(CYW_OK);
}

static uint32_t crc_back(uint32_t s, uint8_t b) {  // the state before this byte
    for (int k = 7; k >= 0; k--) {
        uint32_t f = s & 1;
        s = (s ^ (f ? 0x65b : 0)) >> 1 | (f ^ (b >> k & 1)) << 23;
    }
    return s;
}

// The buffer has the data and the CRC, but not the header with the length. So each length is tried:
// the CRC, taken back through the data, must lead to the start value. Returns the length, 0 = none.
static int adv_length(const uint8_t *p, uint8_t *head) {
    for (int n = 6; n <= 37; n++) {
        const uint8_t *c = p + ((n + 3) & ~3);
        uint32_t v = c[0] | c[1] << 8 | c[2] << 16, s = 0;
        for (int k = 0; k < 24; k++)
            s |= (v >> k & 1) << (23 - k);
        for (int i = n - 1; i >= 0; i--)
            s = crc_back(s, p[i]);
        s = crc_back(s, n);
        for (int h = 0; h < 128; h++)  // kinds 0, 2, 4, 6; bits 5 and 6 are flags, 3 and 4 are 0
            if (!(h & 0x19) && crc_back(s, h) == ADV_CRC_START) {
                *head = h;
                return n;
            }
    }
    return 0;
}

int cyw_bt_adv_recv(struct cyw_bt_adv *a) {
    if (cyw_bt_owner != CYW_BT_FIRMWARE || mode != TEST_LISTEN || !adv)
        return CYW_E_NOT_STARTED;
    uint32_t b[11];
    uint8_t *p = (uint8_t *)b, head = 0;
    for (int i = 0; i < 11; i++)
        b[i] = cyw_r32(CYW_BT_WINDOW + BT_LE_HEARD + 4 * i);
    if (result(CYW_OK))
        return CYW_E_BUS;
    int n = adv_length(p, &head);
    if (!n || (n == adv_last_n && head == adv_last_head && !memcmp(p, adv_last, n)))
        return CYW_E_TIMEOUT;
    memcpy(adv_last, p, n);
    adv_last_n = n;
    adv_last_head = head;
    a->kind = head & 15;
    a->random = head >> 6 & 1;
    for (int i = 0; i < 6; i++)
        a->address[i] = p[5 - i];
    a->len = n - 6;
    memcpy(a->data, p + 6, n - 6);
    return CYW_OK;
}

int cyw_bt_air_stop(void) {
    int e = mode ? command(TEST_END, NULL, 0) : CYW_OK;
    mode = 0;
    return e;
}
