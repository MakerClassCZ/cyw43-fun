// Host code with RAM and a few Bluetooth registers instead of a board. See offline.py.
#include <assert.h>
#include <stdio.h>
#include "cyw/bluetooth.h"
#include "cyw/regs.h"
#include "private.h"

enum { BASE = 0x70000, INDEX = BASE + 0x2000, LE = CYW_BT_WINDOW + BT_LE_ACCESS_ADDRESS };
static uint8_t ram[CYW_RAM_BYTES];
static uint32_t ctrl, access_address, crc_start, commands, le_control, le_index;
static uint32_t heard[11];
static bool failed, reject_write;

void cyw_log_reset(int cpu) {}
void cyw_ring(void) {}
bool cyw_chip_reset(void) { return false; }
bool cyw_bus_busy(void) { return false; }
bool cyw_bus_failed(void) {
    bool was = failed;
    failed = false;
    return was;
}

void cyw_bus_read(uint32_t a, void *p, size_t n) {
    assert(a + n <= sizeof ram);
    memcpy(p, ram + a, n);
}

void cyw_bus_read_start(uint32_t a, void *p, size_t n) {
    cyw_bus_read(a, p, n);
}

void cyw_bus_write(uint32_t a, const void *p, size_t n) {
    assert(a + n <= sizeof ram);
    if (reject_write)
        failed = true;
    else
        memcpy(ram + a, p, n);
}

uint32_t cyw_r32(uint32_t a) {
    uint32_t offset = a - (CYW_BT_WINDOW + BT_LE_HEARD);
    if (offset < sizeof heard)
        return heard[offset / 4];
    if (a == CYW_BT_WINDOW + BT_LE_CONTROL)
        return le_control;
    if (a == CYW_BT_WINDOW + BT_LE_WHITEN_INDEX)
        return le_index;
    if (a == CC_BT_CTRL)
        return ctrl;
    if (a == LE)
        return access_address;
    if (a == CYW_BT_WINDOW + BT_LE_CRC_START)
        return crc_start;
    uint32_t v = 0;
    if (a < sizeof ram)
        cyw_bus_read(a, &v, 4);
    return v;
}

void cyw_w32(uint32_t a, uint32_t v) {
    if (a == CYW_BT_WINDOW + BT_LE_CONTROL)
        le_control = v;
    if (a == CYW_BT_WINDOW + BT_LE_WHITEN_INDEX)
        le_index = v;
    if (a == LE && !reject_write)
        access_address = v;
    if (a == CYW_BT_WINDOW + BT_LE_CRC_START && !reject_write)
        crc_start = v;
    if (a < sizeof ram)
        cyw_bus_write(a, &v, 4);
    if (a == INDEX) {  // answer the first LE receive command after each power cycle
        assert(ram[BASE + 4] == 0x1d && ram[BASE + 5] == 0x20);
        const uint8_t event[12] = {6, 0, 0, CYW_HCI_EVENT, 0x0e, 4, 1, 0x1d, 0x20, 0};
        memcpy(ram + BASE + 0x1000, event, sizeof event);
        cyw_w32(INDEX + 8, sizeof event);
        access_address = 0x71764129;
        commands++;
    }
}

static void bluetooth(void) {
    for (int awake = 0; awake < 2; awake++) {
        cyw_bt_owner = CYW_BT_FREE;
        ctrl = awake ? CC_BT_CTRL_FW_READY_M : 0;
        assert(cyw_bt_firmware(BASE) == CYW_E_NO_START);
        assert(cyw_bt_firmware(BASE) != CYW_OK);
        assert(cyw_hci_send(CYW_HCI_COMMAND, "x", 1) == CYW_E_NO_START);
    }
    ctrl = CC_BT_CTRL_FW_READY_M | CC_BT_CTRL_AWAKE_M;
    for (int i = 0; i < 2; i++) {
        cyw_bt_owner = CYW_BT_FREE;
        assert(cyw_bt_firmware(BASE) == CYW_OK);
        assert(cyw_bt_firmware(BASE) == CYW_OK);
        assert(cyw_bt_air_listen(2402, 0x12345678) == CYW_OK);
        assert(commands == i + 1 && access_address == 0x12345678);
    }
    reject_write = true;
    assert(cyw_bt_air_listen(2402, 0x12345678) == CYW_E_BUS);
    reject_write = false;

    // Same address, then an extra byte, then a different header with the same data.
    struct cyw_bt_adv a;
    assert(cyw_bt_adv_listen(2402) == CYW_OK);
    heard[0] = 0x03020100;
    heard[1] = 0x0504;
    heard[2] = 0x5ed638;
    assert(cyw_bt_adv_recv(&a) == CYW_OK && a.len == 0 && a.kind == 2);
    assert(cyw_bt_adv_recv(&a) == CYW_E_TIMEOUT);
    heard[1] = 0x060504;
    heard[2] = 0xeeee48;
    assert(cyw_bt_adv_recv(&a) == CYW_OK && a.len == 1 && a.data[0] == 6);
    heard[2] = 0x87b658;
    assert(cyw_bt_adv_recv(&a) == CYW_OK && a.kind == 4);
}

static void queues(void) {
    const cyw_program_t p = {.wifi = true}, bt = {.bt = true};
    cyw_wifi_base = 0x20000;
    cyw_box_init(CYW_WIFI_CPU, 96, &p);
    const uint32_t queue[] = {1, 3, 0, 0, 22, 0, 0, 11};
    cyw_put(&p, 0x400, queue, sizeof queue);
    uint32_t v[2];
    assert(cyw_pop_start(&p, 0x400, 4, 3, v, 2) == 1);
    assert(cyw_pop_items(&p, 0x400, 4, 3, v, 2) == CYW_E_BUSY);
    cyw_box_init(CYW_BT_CPU, 48, &bt);
    assert(cyw_pop_finish() == 1 && v[0] == 11);
    assert(cyw_pop_start(&p, 0x400, 4, 3, v, 2) == 1);
    cyw_cancel_pop();
    cyw_wifi_base = 0;
    assert(cyw_pop_finish() == 0 && cyw_r32(0x404) == 0);
    cyw_wifi_base = 0x20000;
    reject_write = true;
    assert(cyw_pop_items(&p, 0x400, 4, 3, v, 2) == CYW_E_BUS);
    reject_write = false;
    assert(cyw_pop_items(&p, 0x400, 4, 3, v, 2) == 1 && v[0] == 22);
}

int main(void) {
    bluetooth();
    queues();
    puts("Host tests passed");
}
