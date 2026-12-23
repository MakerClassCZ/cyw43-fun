// SPDX-License-Identifier: MIT AND BSD-3-Clause
// BTstack on top of cyw/bluetooth.h. What gets set up follows btstack_cyw43.c of pico-sdk
// (BSD-3-Clause, Raspberry Pi).
#include "pico/stdlib.h"
#include "pico/async_context.h"
#include "btstack_config.h"
#include "btstack_memory.h"
#include "btstack_run_loop.h"
#include "btstack_tlv.h"
#include "btstack_tlv_flash_bank.h"
#include "hci.h"
#include "hci_transport.h"
#ifdef ENABLE_BLE
#include "ble/le_device_db_tlv.h"
#endif
#ifdef ENABLE_CLASSIC
#include "classic/btstack_link_key_db_tlv.h"
#endif
#include "pico/btstack_flash_bank.h"
#include "pico/btstack_run_loop_async_context.h"
#include "cyw/bluetooth.h"

#ifndef CYW_BTSTACK_POLL_MS
#define CYW_BTSTACK_POLL_MS 1  // how often to look for packets; a look takes a few us
#endif
static uint32_t buffer;
static bool is_open;
static void (*handler)(uint8_t type, uint8_t *packet, uint16_t size);
static btstack_timer_source_t timer;
static uint8_t room[HCI_INCOMING_PRE_BUFFER_SIZE + HCI_INCOMING_PACKET_BUFFER_SIZE]
    __attribute__((aligned(4)));

static void poll(btstack_timer_source_t *t) {
    uint8_t type, *packet = room + HCI_INCOMING_PRE_BUFFER_SIZE;
    int n;
    while (is_open && (n = cyw_hci_recv(&type, packet, HCI_INCOMING_PACKET_BUFFER_SIZE)) > 0)
        handler(type, packet, n);
    if (is_open) {
        btstack_run_loop_set_timer(t, CYW_BTSTACK_POLL_MS);
        btstack_run_loop_add_timer(t);
    }
}

static void init(const void *config) {}

static int start(void) {
    int e = cyw_bt_firmware(buffer);
    if (e)
        return e;
    is_open = true;
    btstack_run_loop_set_timer_handler(&timer, poll);
    btstack_run_loop_set_timer(&timer, 0);
    btstack_run_loop_add_timer(&timer);
    return 0;
}

static int stop(void) {
    is_open = false;
    btstack_run_loop_remove_timer(&timer);
    return 0;
}

static void set_handler(void (*h)(uint8_t, uint8_t *, uint16_t)) {
    handler = h;
}

static int send(uint8_t type, uint8_t *packet, int size) {
    return cyw_hci_send(type, packet, size);
}

static const hci_transport_t transport = {.name = "cyw43-fun",
                                          .init = init,
                                          .open = start,
                                          .close = stop,
                                          .register_packet_handler = set_handler,
                                          .send_packet = send};

void cyw_btstack_init(struct async_context *context, uint32_t at) {
    static btstack_tlv_flash_bank_t bank;
    buffer = at;
    btstack_memory_init();
    btstack_run_loop_init(btstack_run_loop_async_context_get_instance(context));
    hci_init(&transport, NULL);
    const btstack_tlv_t *tlv = btstack_tlv_flash_bank_init_instance(
        &bank, pico_flash_bank_instance(), NULL);  // bonds are kept at the end of the flash
    btstack_tlv_set_instance(tlv, &bank);
#ifdef ENABLE_CLASSIC
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance(tlv, &bank));
#endif
#ifdef ENABLE_BLE
    le_device_db_tlv_configure(tlv, &bank);
#endif
}
