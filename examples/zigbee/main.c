// A Zigbee light: the LED of the board. avr-zigbee runs in the Pico, the Wi-Fi chip is its radio,
// see ../ieee802154/radio.c. Commands on USB, with Enter:
//   j 20    joins the open network on channel 20 (11 to 26); let the coordinator accept devices
//   t       switches the light here, the coordinator is told
//   s       state
//   l       leaves the network and forgets it
//   r       restarts the board
// The network is kept in the flash, with its key, and used again after a restart.
#include <stdio.h>
#include <stdlib.h>
#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "cyw/regs.h"
#include "port.h"
#include "zb_nwk.h"
#include "zb_platform.h"
#include "zb_stack.h"
#include "zb_zcl.h"

enum { ON_OFF = 6 };  // the cluster of switches and lights

static uint8_t on;

static void led(uint32_t lit) {  // it hangs on pin 0 of the Wi-Fi chip
    cyw_w32(CC_PIN_GROUP, 0);
    cyw_w32(CC_PIN_FUNCTION, (cyw_r32(CC_PIN_FUNCTION) & ~0xfu) | 1);  // connect it to the GPIO registers
    cyw_w32(CC_GPIO_CONTROL, cyw_r32(CC_GPIO_CONTROL) & ~1u);
    cyw_w32(CC_GPIO_OUT, (cyw_r32(CC_GPIO_OUT) & ~1u) | lit);
    cyw_w32(CC_GPIO_OE, cyw_r32(CC_GPIO_OE) | 1);
}

static void show(void) {
    led(on);
    printf("light %s\n", on ? "on" : "off");
}

// ---- what the device is ------------------------------------------------------------------------

static uint8_t command(uint16_t cluster, uint8_t cmd, const uint8_t *data, uint8_t bytes) {
    if (cluster != ON_OFF || cmd > 2)
        return ZCL_UNSUP_CLUSTER_CMD;
    on = cmd == 2 ? !on : cmd;  // 0 off, 1 on, 2 the other one
    show();
    return ZCL_SUCCESS;
}

static uint8_t zcl_version = 8, app_version = 1, power_source = 1;
static uint16_t identify_time, revision = 2;

// "Which one are you?": the LED blinks for some seconds, identify_time says how many are left
static uint32_t half_seconds, next_blink;

static void identify(uint16_t seconds) {
    printf("identify %u s\n", seconds);
    identify_time = seconds;
    half_seconds = 2 * seconds;
    next_blink = time_us_32();
    led(on);
}

static void blink(void) {
    if (!half_seconds || (int32_t)(time_us_32() - next_blink) < 0)
        return;
    next_blink += 500000;
    half_seconds--;
    identify_time = (half_seconds + 1) / 2;
    led(half_seconds ? half_seconds & 1 : on);
}

static const uint16_t clusters[] = {ZCL_CLUSTER_BASIC, ZCL_CLUSTER_IDENTIFY, ON_OFF};
static const zb_zcl_attr_t attributes[] = {
    {ZCL_CLUSTER_BASIC, 0, ZCL_U8, 0, &zcl_version},
    {ZCL_CLUSTER_BASIC, 1, ZCL_U8, 0, &app_version},
    {ZCL_CLUSTER_BASIC, 4, ZCL_STR, 0, "cyw43-fun"},
    {ZCL_CLUSTER_BASIC, 5, ZCL_STR, 0, "Pico W light"},
    {ZCL_CLUSTER_BASIC, 7, ZCL_ENUM8, 0, &power_source},
    {ZCL_CLUSTER_BASIC, 0xfffd, ZCL_U16, 0, &revision},
    {ZCL_CLUSTER_IDENTIFY, 0, ZCL_U16, ZCL_A_WRITABLE, &identify_time},
    {ZCL_CLUSTER_IDENTIFY, 0xfffd, ZCL_U16, 0, &revision},
    {ON_OFF, 0, ZCL_BOOL, ZCL_A_REPORTABLE, &on},
    {ON_OFF, 0xfffd, ZCL_U16, 0, &revision},
};
static const zb_zcl_report_cfg_t reports[] = {
    {ON_OFF, 0, 0, 300, 0}};  // each change, and every 5 minutes
static const zb_device_t device = {
    .ep = 1,
    .profile = ZB_PROFILE_HA,
    .device_id = 0x0100,  // a light that can be on or off
    .device_version = 1,
    .in = clusters,
    .n_in = count_of(clusters),
    .attrs = attributes,
    .n_attrs = count_of(attributes),
    .report_defaults = reports,
    .n_report_defaults = count_of(reports),
    .on_command = command,
    .on_identify = identify,
};

// ---- commands ----------------------------------------------------------------------------------

typedef struct {
    zb_beacon_t beacon;
    bool found;
} choice_t;

static void on_beacon(const zb_beacon_t *b, void *to) {
    choice_t *best = to;
    printf("network %04x, device %04x, %d dBm, %s\n", b->pan, b->coord.short_addr, b->rssi,
           b->permit_join ? "open" : "closed");
    if (b->zigbee && b->permit_join && b->ed_cap && (!best->found || b->rssi > best->beacon.rssi)) {
        best->beacon = *b;
        best->found = true;
    }
}

static void join(uint32_t channel) {
    choice_t best = {0};
    if (channel < 11 || channel > 26) {
        printf("j and a channel, 11 to 26\n");
        return;
    }
    port_only(channel);
    for (int i = 0; i < 3 && !best.found; i++)  // answers of two networks can collide
        zb_mac_active_scan(1u << channel, 200, on_beacon, &best);
    if (!best.found)
        printf("no open network here\n");
    if (zb_stack_state() != ZB_ST_IDLE) {  // back to the network we have, to stay or to say goodbye
        port_only(zb_mac.channel);
        zb_plat_set_channel(zb_mac.channel);
        zb_plat_set_addr(zb_mac.pan, zb_mac.short_addr, zb_mac.ieee);
        zb_plat_set_promisc(false);
        if (best.found)
            zb_stack_leave();
    }
    if (best.found) {
        port_only(channel);
        zb_stack_join(&best.beacon);
    }
}

static void run(const char *line) {
    switch (line[0]) {
    case 'j':
        join(atoi(line + 1));
        break;
    case 't':
        on = !on;
        show();
        break;
    case 's':
        printf("%s, network %04x, channel %u, address %04x, light %s\n",
               zb_stack_state_name(zb_stack_state()), zb_mac.pan, zb_mac.channel, zb_mac.short_addr,
               on ? "on" : "off");
        port_print();
        break;
    case 'l':
        zb_stack_leave();
        break;
    case 'r':
        watchdog_reboot(0, 0, 10);
        break;
    }
}

static void console(void) {
    static char line[16];
    static uint32_t n;
    int c = getchar_timeout_us(0);
    if (c == '\r' || c == '\n') {
        line[n] = 0;
        n = 0;
        run(line);
    } else if (c >= 0 && n < sizeof line - 1) {
        line[n++] = c;
    }
}

int main(void) {
    stdio_init_all();
    port_start();
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    id.id[7] = (id.id[7] & 0xfe) | 2;  // lowest byte first; an address that nobody has registered
    zb_stack_init(id.id, port_counter());
    zb_zcl_init(&device);
    if (zb_stack_resume())
        port_only(zb_mac.channel);
    show();
    zb_state_t last = ZB_ST_IDLE;
    while (true) {
        zb_stack_task();
        if (zb_stack_state() != last) {
            last = zb_stack_state();
            printf("%s\n", zb_stack_state_name(last));
        }
        cyw_print_log();
        console();
        blink();
    }
}
