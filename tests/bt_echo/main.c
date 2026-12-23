// Test: a classic serial port that sends everything back, while the Wi-Fi CPU counts primes.
// tests/bt.py is the other side.
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/async_context_poll.h"
#include "btstack.h"
#include "cyw/bluetooth.h"
#include "work.h"

enum { Q = 8 };  // packets on their way back

static uint8_t data[Q][1000];
static uint16_t len[Q], cid;
static uint32_t in, out, total, answers, wrong;
static btstack_timer_source_t tick;
static btstack_packet_callback_registration_t events;

static void
on_tick(btstack_timer_source_t *t) {  // the program in the Wi-Fi CPU gets work all the time
    static uint32_t since;
    uint32_t r;
    if (cyw_ready(&work)) {
        if (answers++)  // not before the first start
            wrong += work_primes_wait(&r) || r != 2262;
        work_primes_start(20000);
    }
    if (++since == 100) {
        since = 0;
        bd_addr_t a;
        gap_local_bd_addr(a);
        printf("%s, echo %lu bytes, primes %lu times, %lu wrong\n", bd_addr_to_str(a), total,
               answers, wrong);
    }
    btstack_run_loop_set_timer(t, 10);
    btstack_run_loop_add_timer(t);
}

static void on_event(uint8_t type, uint16_t channel, uint8_t *p, uint16_t size) {
    if (type == RFCOMM_DATA_PACKET) {
        if (in - out == Q)
            panic("overrun");
        memcpy(data[in % Q], p, len[in % Q] = size);
        in++;
        rfcomm_request_can_send_now_event(cid);
        return;
    }
    if (type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(p)) {
    case RFCOMM_EVENT_INCOMING_CONNECTION:
        rfcomm_accept_connection(rfcomm_event_incoming_connection_get_rfcomm_cid(p));
        break;
    case RFCOMM_EVENT_CHANNEL_OPENED:
        cid = rfcomm_event_channel_opened_get_rfcomm_cid(p);
        in = out = 0;
        break;
    case RFCOMM_EVENT_CAN_SEND_NOW:
        if (in != out) {
            if (rfcomm_send(cid, data[out % Q], len[out % Q]))
                wrong++;
            total += len[out++ % Q];
            rfcomm_grant_credits(cid, 1);
        }
        if (in != out)
            rfcomm_request_can_send_now_event(cid);
        break;
    }
}

int main(void) {
    static async_context_poll_t loop;
    stdio_init_all();
    int e = cyw_run(&work);
    if (e)
        for (;;) {
            printf("%s\n", cyw_strerror(e));
            sleep_ms(1000);
        }
    async_context_poll_init_with_defaults(&loop);
    cyw_btstack_init(&loop.core, work_hci);
    events.callback = on_event;
    hci_add_event_handler(&events);
    gap_set_security_mode(GAP_SECURITY_MODE_2);
    gap_set_security_level(LEVEL_0);  // no pairing; before rfcomm_init()
    l2cap_init();
    rfcomm_init();
    rfcomm_register_service_with_initial_credits(on_event, 1, 990, Q);
    gap_set_local_name("cyw43-fun echo");
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_auto_accept(1);
    gap_connectable_control(1);
    gap_discoverable_control(1);
    gap_set_page_scan_activity(0x100, 0x12);
    gap_set_page_scan_type(
        PAGE_SCAN_MODE_INTERLACED);  // a PC connects in 0.3 s; the default takes 1.5 to 5 s
    if ((e = hci_power_control(HCI_POWER_ON)))
        printf("Bluetooth: %s\n", cyw_strerror(e));
    btstack_run_loop_set_timer_handler(&tick, on_tick);
    btstack_run_loop_set_timer(&tick, 100);
    btstack_run_loop_add_timer(&tick);
    btstack_run_loop_execute();
}
