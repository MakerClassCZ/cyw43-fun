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
    KIND = 2,                   // first byte of the header
    CRC_START = 0x2f9c51,
    TEST_END = 0x201f,          // HCI commands
    TEST_SEND = 0x201e,
    TEST_LISTEN = 0x201d,
    TEST_ADDRESS = 0x71764129,  // access address of LE test packets
};

static uint32_t mode, at, sent;  // mode: 0 or the test that runs
static uint8_t number, last[252], old[252];
static bool number_set;
static int last_n, old_n;  // bytes in last[] and old[], -1 = none

// The baseband page answers late now and then (7 to 15 % of the reads here): the bus reports it and
// the next read is good. Reads of BT_LE_HEARD did not fail in 150000.
static bool lost;  // the bus did not answer at all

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
            break;
    }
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

static int test(uint32_t want, uint32_t mhz) {
    if (mhz < 2402 || mhz > 2480 || mhz & 1)
        return CYW_E_RANGE;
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
    for (uint32_t t = time_us_32(); r(BT_LE_ACCESS_ADDRESS) != TEST_ADDRESS && time_us_32() - t < 50000;)
        ;
    sleep_us(200);
    w(BT_LE_ACCESS_ADDRESS, 0);  // nothing goes out or comes in until the caller has set the rest
    mode = want;
    at = mhz;
    sent = 37;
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

int cyw_bt_air_send(uint32_t mhz, uint32_t address, const void *data, size_t len) {
    if (len > CYW_BT_AIR_MAX)
        return CYW_E_TOO_BIG;
    int e = test(TEST_SEND, mhz);
    if (e)
        return e;
    w(BT_LE_ACCESS_ADDRESS, 0);  // nobody hears a packet that is half changed
    sleep_us(sent * 8 + 250);
    uint32_t b[64] = {0};
    uint8_t *p = (uint8_t *)b;
    p[0] = len;
    if (!number_set)
        number = time_us_32();  // not the same after every start
    number_set = true;
    p[1] = ++number;
    memcpy(p + 2, data, len);
    for (uint32_t i = 0; i < len + 2; i += 4)
        w(BT_LE_SEND + i, b[i / 4]);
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
    int e = test(TEST_LISTEN, mhz);
    if (e)
        return e;
    w(BT_LE_ACCESS_ADDRESS, address);
    w(BT_LE_CRC_START, CRC_START);
    last_n = old_n = heard(old);  // the buffer keeps the last packet of an earlier listen
    if (old_n > 0)
        memcpy(last, old, old_n);
    return result(CYW_OK);
}

int cyw_bt_air_recv(void *data, size_t size) {
    if (mode != TEST_LISTEN)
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

int cyw_bt_air_stop(void) {
    int e = mode ? command(TEST_END, NULL, 0) : CYW_OK;
    mode = 0;
    return e;
}
