// The Wi-Fi CPU watches the Wi-Fi channels with our own program, and the Pico hands the result out
// over Bluetooth, both kinds at once: LE (a characteristic to read or subscribe to, for example
// with nRF Connect) and classic (a serial port, one line a second).
#include <math.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/async_context_poll.h"
#include "btstack.h"
#include "cyw/bluetooth.h"
#include "survey.h"
#include "profile.h"

static const uint16_t VALUE =
    ATT_CHARACTERISTIC_43790002_5D4B_4C59_A1B0_0C7943439000_01_VALUE_HANDLE;
static int8_t db[13];
static char line[100];
static bool line_new;
static hci_con_handle_t le = HCI_CON_HANDLE_INVALID;
static uint16_t serial;
static btstack_timer_source_t second;
static btstack_packet_callback_registration_t events;

// 88 dB = 76 dB of gain and the factor 16 of cyw_radio_level(); the zero is ours, not dBm
static void every_second(btstack_timer_source_t *t) {
    uint32_t v[14] = {0};
    int n = 0;
    survey_read_level(0, 14, v);
    for (int i = 0; i < 13; i++) {
        db[i] = v[i + 1] ? lroundf(10 * log10f(v[i + 1])) - 88 : -128;
        n += snprintf(line + n, sizeof line - n, "%d ", db[i]);
    }
    snprintf(line + n, sizeof line - n, "\r\n");
    line_new = true;
    bd_addr_t a;
    gap_local_bd_addr(a);
    printf("%s %s: %s", bd_addr_to_str(a), hci_get_state() == HCI_STATE_WORKING ? "on" : "starting",
           line);
    if (le != HCI_CON_HANDLE_INVALID)
        att_server_request_can_send_now_event(le);
    if (serial)
        rfcomm_request_can_send_now_event(serial);
    btstack_run_loop_set_timer(t, 1000);
    btstack_run_loop_add_timer(t);
}

static uint16_t on_read(hci_con_handle_t c, uint16_t handle, uint16_t offset, uint8_t *to,
                        uint16_t size) {
    return handle == VALUE
               ? att_read_callback_handle_blob((const uint8_t *)db, sizeof db, offset, to, size)
               : 0;
}

static int on_write(hci_con_handle_t c, uint16_t handle, uint16_t mode, uint16_t offset,
                    uint8_t *data, uint16_t size) {
    if (handle == VALUE + 1)
        le = little_endian_read_16(data, 0) & 1 ? c : HCI_CON_HANDLE_INVALID;  // subscribed or not
    return 0;
}

static void on_event(uint8_t type, uint16_t channel, uint8_t *p, uint16_t size) {
    if (type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(p)) {
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        if (hci_event_disconnection_complete_get_connection_handle(p) == le)
            le = HCI_CON_HANDLE_INVALID;
        break;
    case ATT_EVENT_CAN_SEND_NOW:
        att_server_notify(le, VALUE, (const uint8_t *)db, sizeof db);
        break;
    case RFCOMM_EVENT_INCOMING_CONNECTION:
        rfcomm_accept_connection(rfcomm_event_incoming_connection_get_rfcomm_cid(p));
        break;
    case RFCOMM_EVENT_CHANNEL_OPENED:
        if (!rfcomm_event_channel_opened_get_status(p))
            serial = rfcomm_event_channel_opened_get_rfcomm_cid(p);
        break;
    case RFCOMM_EVENT_CHANNEL_CLOSED:
        serial = 0;
        break;
    case RFCOMM_EVENT_CAN_SEND_NOW:
        if (line_new) {
            rfcomm_send(serial, (uint8_t *)line, strlen(line));
            line_new = false;
        }
        break;
    }
}

int main(void) {
    static async_context_poll_t loop;
    static uint8_t sdp[150];
    static const uint8_t adv[] = {2,
                                  BLUETOOTH_DATA_TYPE_FLAGS,
                                  2,
                                  10,
                                  BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME,
                                  'c',
                                  'y',
                                  'w',
                                  '4',
                                  '3',
                                  '-',
                                  'f',
                                  'u',
                                  'n'};
    stdio_init_all();
    int e = cyw_run(&survey);
    if (e)
        for (;;) {
            printf("%s\n", cyw_strerror(e));
            sleep_ms(1000);
        }

    async_context_poll_init_with_defaults(&loop);
    cyw_btstack_init(&loop.core, survey_hci);
    events.callback = on_event;
    hci_add_event_handler(&events);
    l2cap_init();
    sm_init();
    att_server_init(profile_data, on_read, on_write);
    att_server_register_packet_handler(on_event);
    bd_addr_t none = {0};
    gap_advertisements_set_params(160, 160, 0, 0, none, 7, 0);
    gap_advertisements_set_data(sizeof adv, (uint8_t *)adv);
    gap_advertisements_enable(1);

    rfcomm_init();
    rfcomm_register_service(on_event, 1, 500);
    sdp_init();
    spp_create_sdp_record(sdp, sdp_create_service_record_handle(), 1, "Wi-Fi channels");
    sdp_register_service(sdp);
    gap_set_local_name("cyw43-fun");
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_auto_accept(1);
    gap_discoverable_control(1);

    gap_set_page_scan_activity(0x100, 0x12);
    gap_set_page_scan_type(
        PAGE_SCAN_MODE_INTERLACED);  // a PC connects in 0.3 s; the default takes 1.5 to 5 s
    if ((e = hci_power_control(HCI_POWER_ON)))
        printf("Bluetooth: %s\n", cyw_strerror(e));
    btstack_run_loop_set_timer_handler(&second, every_second);
    btstack_run_loop_set_timer(&second, 1000);
    btstack_run_loop_add_timer(&second);
    btstack_run_loop_execute();
}
