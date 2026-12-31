// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Start of the Bluetooth firmware and its two packet rings. The protocol follows cybt_shared_bus of
// pico-sdk, where the Wi-Fi driver does this.
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/bluetooth.h"
#include "cyw/regs.h"
#include "private.h"
#ifndef CYW43_RESOURCE_ATTRIBUTE
#define CYW43_RESOURCE_ATTRIBUTE
#endif
#include "cyw43_btfw_43439.h"

enum {
    RING = 0x1000,
    SEND = 0,
    RECV = RING,
    INDEX = 2 * RING
};  // indexes: send in, send out, receive in, receive out

static uint32_t base, host_ctrl, in, out;  // in: where we write, out: where we read

static void control(uint32_t v) {
    host_ctrl = v;
    cyw_w32(CC_BT_HOST_CTRL, v);
}

static void kick(void) {
    control(host_ctrl ^ CC_BT_HOST_CTRL_DATA_VALID_M);
}

// Records of an Intel HEX file in binary: length, address (2), type, data. The one for BT_HOOK
// starts the firmware, so it goes last.
static void download(void) {
    const uint8_t *p = cyw43_btfw_43439 + cyw43_btfw_43439[0] + 2,
                  *end = cyw43_btfw_43439 + cyw43_btfw_43439_len;
    uint32_t high = 0, at = 0, n = 0, start = 0;
    uint8_t w[64];
    for (;; p += 4 + p[0]) {
        bool data = p < end && p[3] == 0;
        uint32_t a = p < end ? high | p[1] << 8 | p[2] : 0;
        if (n && (!data || a != at + n)) {
            while (n & 3)
                w[n++] = 0;
            cyw_write(CYW_BT_WINDOW + at, w, n);
            n = 0;
        }  // a gap
        if (p >= end || p[3] == 1)
            break;
        if (p[3] == 4)
            high = p[4] << 24 | p[5] << 16;
        if (!data)
            continue;
        if (a == BT_HOOK) {
            memcpy(&start, p + 4, 4);
            continue;
        }
        if (!n)
            at = a;
        for (uint32_t i = 0; i < p[0]; i++) {
            w[n++] = p[4 + i];
            if (n == sizeof w) {
                cyw_write(CYW_BT_WINDOW + at, w, n);
                at += n;
                n = 0;
            }
        }
    }
    cyw_w32(CYW_BT_WINDOW + BT_HOOK, start);
}

static int start(uint32_t buffer) {
    if (cyw_bt_owner == CYW_BT_FIRMWARE && buffer == base)
        return CYW_OK;
    if (cyw_bt_owner != CYW_BT_FREE)
        return CYW_E_BT_BUSY;
    // A partial download also owns the CPU until the next power cycle, but cannot take packets.
    cyw_bt_owner = CYW_BT_STARTING;
    cyw_bt_air_reset();
    base = buffer;
    in = out = 0;
    static const uint8_t zero[64];
    for (uint32_t i = 0; i < CYW_HCI_BYTES; i += 16)
        cyw_write(base + i, zero, 16);
    cyw_w32(CC_BT_BUFFER, base);  // the firmware reads it when it starts
    cyw_w32(CYW_BT_WINDOW + BT_WLAN_PWRUP, 3);
    sleep_ms(20);
    download();
    for (int i = 0; !(cyw_r32(CC_BT_CTRL) & CC_BT_CTRL_FW_READY_M); i++) {
        if (i == 1000)
            return CYW_E_NO_START;
        sleep_ms(1);
    }
    cyw_write(base + INDEX, zero, 16);
    control(cyw_r32(CC_BT_HOST_CTRL) | CC_BT_HOST_CTRL_WAKE_BT_M);  // it stays awake
    for (int i = 0; !(cyw_r32(CC_BT_CTRL) & CC_BT_CTRL_AWAKE_M); i++) {
        if (i == 300)
            return CYW_E_NO_START;
        sleep_ms(1);
    }
    control(host_ctrl | CC_BT_HOST_CTRL_HOST_READY_M);
    kick();
    return CYW_OK;
}

int cyw_bt_firmware(uint32_t buffer) {
    int e = cyw_bus_result(start(buffer));
    if (!e)
        cyw_bt_owner = CYW_BT_FIRMWARE;
    return e;
}

static void put(const void *from, uint32_t n) {
    uint32_t first = MIN(n, RING - in);
    cyw_write(base + SEND + in, from, first);
    if (n > first)
        cyw_write(base + SEND, (const uint8_t *)from + first, n - first);
    in = (in + ((n + 3) & ~3u)) % RING;
}

static void get(uint32_t at, void *to, uint32_t n) {
    at %= RING;
    uint32_t first = MIN(n, RING - at);
    cyw_read(base + RECV + at, to, first);
    if (n > first)
        cyw_read(base + RECV, (uint8_t *)to + first, n - first);
}

int cyw_hci_send(uint8_t type, const void *packet,
                 size_t len) {  // on the ring: length (3 bytes), type, packet, filled up to 4 bytes
    uint32_t need = 4 + ((len + 3) & ~3u), h = len | (uint32_t)type << 24, t0 = time_us_32(), old = in;
    if (cyw_bt_owner != CYW_BT_FIRMWARE)
        return CYW_E_NO_START;
    if (len > RING - 8)
        return CYW_E_TOO_BIG;
    while ((cyw_r32(base + INDEX + 4) - in - 4) % RING < need)
        if (time_us_32() - t0 > 100000)
            return CYW_E_TIMEOUT;
    put(&h, 4);
    put(packet, len);
    int e = cyw_bus_result(CYW_OK);
    if (e) {
        in = old;  // not sent
        return e;
    }
    cyw_w32(base + INDEX, in);
    kick();
    return CYW_OK;
}

int cyw_hci_recv(uint8_t *type, void *packet, size_t size) {
    if (cyw_bt_owner != CYW_BT_FIRMWARE)
        return CYW_E_NO_START;
    uint32_t have = (cyw_r32(base + INDEX + 8) - out) % RING, h;
    if (have < 4)
        return cyw_bus_result(0);
    get(out, &h, 4);
    int e = cyw_bus_result(CYW_OK);
    if (e)
        return e;
    uint32_t len = h & 0xffffff, whole = 4 + ((len + 3) & ~3u);
    if (have < whole)
        return whole > RING ? CYW_E_FAULT : 0;
    if (len <= size)
        get(out + 4, packet, len);
    e = cyw_bus_result(CYW_OK);
    if (e)
        return e;  // the packet stays there
    *type = h >> 24;
    out = (out + whole) % RING;
    cyw_w32(base + INDEX + 12, out);
    kick();
    return len <= size ? (int)len : CYW_E_TOO_BIG;
}
