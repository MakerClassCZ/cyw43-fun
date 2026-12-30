// Bluetooth LE Long Range: prints extended advertisements, and the Remote ID of drones in them.
// Commands on USB, with Enter:
//   c 38             channel to listen on: 37, 38 or 39; senders use all three
//   n Hello          advertises this name twice a second, until `x`
//   x                stop
//   r 2              data rate of `n`: 8 = 125 kb/s, 2 = 500 kb/s
//   p 0              power in dBm, -4 to 10
//   s                state
// It sends nothing before `n`. Only use a power that is allowed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "ble_long_range.h"

enum { DATA_CHANNEL = 17 };  // 2440 MHz, where the name is sent

static uint32_t channel = 38, rate = 8;
static int power = -4;
static char name[30];

static void restart(void) {
    int result;
    cyw_check(ble_long_range_start(channel, power, &result));
    printf("channel %lu, %d dBm: %s\n", channel, power, cyw_strerror(result));
}

static void print_text(const uint8_t *s, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        putchar(s[i] >= ' ' && s[i] < 127 ? s[i] : '.');
}

static int32_t int32(const uint8_t *p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void show_remote_id(const uint8_t *m, uint32_t n) {  // messages of 25 bytes, or a pack
    if (n >= 3 && m[0] >> 4 == 15 && m[1] == 25) {
        for (uint32_t k = 0; k < m[2] && 3 + 25 * (k + 1) <= n; k++)
            if (m[3 + 25 * k] >> 4 != 15)
                show_remote_id(m + 3 + 25 * k, 25);
        return;
    }
    if (n < 25)
        return;
    switch (m[0] >> 4) {
    case 0:
        printf("\n    drone ");
        print_text(m + 2, strnlen((const char *)m + 2, 20));
        break;
    case 1: {
        int up = m[15] | m[16] << 8, speed = m[1] & 1 ? m[3] * 75 + 6375 : m[3] * 25;
        printf("\n    position %.6f %.6f, altitude %.1f m, speed %.2f m/s, direction %d",
               int32(m + 5) / 1e7, int32(m + 9) / 1e7, up / 2.0 - 1000, speed / 100.0,
               m[2] + (m[1] & 2 ? 180 : 0));
        break;
    }
    case 4:
        printf("\n    operator at %.6f %.6f", int32(m + 2) / 1e7, int32(m + 6) / 1e7);
        break;
    case 5:
        printf("\n    operator ");
        print_text(m + 2, strnlen((const char *)m + 2, 20));
        break;
    }
}

static void show(const lr_packet_t *h) {
    const uint8_t *p = h->pdu, *end = p + h->length;
    if ((p[0] & 15) != 7 || h->length < 3 || 3 + (p[2] & 63) > h->length)
        return;
    const uint8_t *data = p + 3 + (p[2] & 63);
    if (data == end)
        return;  // only a pointer to the data
    printf("%lu.%03lu s  %4d dBm  S=%u  channel %2u  ", h->ms / 1000, h->ms % 1000, h->dbm, h->s,
           h->channel);
    if ((p[2] & 63) >= 7 && p[3] & 1)
        printf("%02x:%02x:%02x:%02x:%02x:%02x", p[9], p[8], p[7], p[6], p[5], p[4]);
    while (data + 1 < end && data[0] && data + 1 + data[0] <= end) {
        const uint8_t *d = data + 2;
        uint32_t type = data[1], n = data[0] - 1;
        data += 1 + data[0];
        if (type == 8 || type == 9) {
            printf("  name ");
            print_text(d, n);
        } else if (type == 0x16 && n > 4 && d[0] == 0xfa && d[1] == 0xff && d[2] == 0x0d) {
            printf("  Remote ID");
            show_remote_id(d + 4, n - 4);
        } else {
            printf("  %02x:", (int)type);
            for (uint32_t i = 0; i < n; i++)
                printf("%02x", d[i]);
        }
    }
    printf("\n");
}

static void advertise(void) {
    lr_advertisement_t a = {.channel = DATA_CHANNEL, .s = rate};
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    memcpy(a.address, id.id + 2, 6);
    a.address[0] |= 0xc0;  // a random address that does not change
    uint32_t n = strlen(name);
    a.data[0] = n + 1, a.data[1] = 9;
    memcpy(a.data + 2, name, n);
    a.length = n + 2;
    int result;
    cyw_check(ble_long_range_advertise(&a, &result));
    if (result)
        printf("advertising: %s\n", cyw_strerror(result));
}

static void command(char *line) {
    char *rest = line[1] == ' ' ? line + 2 : line + 1;
    uint32_t v = strtoul(rest, NULL, 10);
    switch (line[0]) {
    case 'c':
        if (v < 37 || v > 39)
            break;
        channel = v;
        restart();
        return;
    case 'p': {
        int dbm = atoi(rest);
        power = dbm < -4 ? -4 : dbm > 10 ? 10 : dbm;
        restart();
        return;
    }
    case 'r':
        if (v != 2 && v != 8)
            break;
        rate = v;
        printf("S=%lu\n", rate);
        return;
    case 'n':
        if (!*rest)
            break;
        snprintf(name, sizeof name, "%s", rest);
        printf("advertising %s\n", name);
        return;
    case 'x':
        name[0] = 0;
        printf("stopped\n");
        return;
    case 's': {
        lr_count_t c;
        cyw_check(ble_long_range_read_count(&c));
        printf("%lu good packets, %lu bad, %lu of %lu data packets received, %lu advertisements "
               "sent\n",
               c.good, c.bad, c.caught, c.followed, c.sent);
        return;
    }
    }
    printf("c CHANNEL, n NAME, x, r RATE, p DBM, s\n");
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_wifi_set_mhz(160));  // the receiver needs all of it
    cyw_check(cyw_run(&ble_long_range));
    restart();
    char line[128];
    absolute_time_t next = get_absolute_time();
    for (uint32_t n = 0;;) {
        lr_packet_t p;
        int k = ble_long_range_pop_packets(&p, 1);
        if (k < 0)
            cyw_check(k);
        if (k > 0)
            show(&p);
        cyw_print_log();
        if (name[0] && time_reached(next)) {
            next = make_timeout_time_ms(500);
            advertise();
        }
        int c = getchar_timeout_us(0);
        if (c == '\r' || c == '\n') {
            line[n] = 0;
            if (n)
                command(line);
            n = 0;
        } else if (c >= 0 && n < sizeof line - 1)
            line[n++] = c;
    }
}
