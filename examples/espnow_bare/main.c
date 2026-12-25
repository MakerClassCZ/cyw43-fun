// ESP-NOW between a Pico W and ESP32 boards without the firmware of the Wi-Fi chip: all of it is
// wlan.c. Shows every message it hears. Commands on USB, with Enter:
//   a hello                 sends this to everybody
//   t aabbccddeeff hello    to one board, and says if it was acknowledged
//   c 6                     channel, 1 to 13
//   s                       my address, and what was on air
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "espnow.h"
#include "wlan.h"  // made from wlan.c

void espnow_address(uint8_t a[6]);

static void state(void) {
    uint8_t m[6];
    wlan_count_t c;
    espnow_address(m);
    cyw_check(wlan_read_count(&c));
    printf("I am %02x%02x%02x%02x%02x%02x, heard %lu frames and %lu broken ones, acknowledged %lu, "
           "%lu came again, %lu lost\n",
           m[0], m[1], m[2], m[3], m[4], m[5], c.good, c.bad, c.acknowledged, c.again, espnow_lost);
}

static void send(const uint8_t to[6], const char *text) {
    uint32_t t = time_us_32();
    int e = espnow_send(to, text, strlen(text));
    t = time_us_32() - t;
    printf("%s, %lu us\n",
           e == ESPNOW_NO_ACK ? "no answer"
           : e                ? "refused"
           : to[0] & 1        ? "sent"
                              : "acknowledged",
           t);
}

static void command(char *line) {
    char *rest = line[0] && line[1] ? line + 2 : "";
    switch (line[0]) {
    case 'a':
        send(espnow_all, rest);
        return;
    case 't': {
        uint8_t to[6];
        char *text = strchr(rest, ' ');
        unsigned long long v = strtoull(rest, NULL, 16);
        if (!text || text - rest != 12)
            break;
        for (int i = 0; i < 6; i++)
            to[i] = v >> (40 - 8 * i);
        send(to, text + 1);
        return;
    }
    case 'c': {
        int c = atoi(rest);
        if (c < 1 || c > 13)
            break;
        printf("channel %lu\n", espnow_start(c));
        return;
    }
    case 's':
        state();
        return;
    }
    printf("a TEXT, t ADDRESS TEXT, c CHANNEL, s\n");
}

int main(void) {
    stdio_init_all();
    espnow_start(1);
    char line[300];
    for (uint32_t n = 0;;) {
        espnow_t m;
        while (espnow_receive(&m)) {
            printf("%02x%02x%02x%02x%02x%02x %d bytes: ", m.from[0], m.from[1], m.from[2],
                   m.from[3], m.from[4], m.from[5], m.bytes);
            for (int i = 0; i < m.bytes; i++)
                putchar(m.data[i] >= ' ' && m.data[i] < 127 ? m.data[i] : '.');
            putchar('\n');
        }
        cyw_print_log();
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
