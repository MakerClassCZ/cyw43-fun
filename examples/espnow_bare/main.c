// ESP-NOW between a Pico W and ESP32 boards without the firmware of the Wi-Fi chip: all of it is
// wlan.c. Shows every message it hears. Commands on USB, with Enter:
//   a hello                 sends this to everybody
//   t aabbccddeeff hello    to one board, and says if it was acknowledged
//   c 6                     channel, 1 to 13
//   k aabbccddeeff PMK LMK  encrypts what goes to this board and comes from it; two keys of 16
//                           characters, the same there. Without keys: not any more
//   s                       my address, and what was on air
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "espnow.h"
#include "wlan.h"  // made from wlan.c
#include "bare.h"

static void state(void) {
    uint8_t m[6];
    wlan_count_t c;
    espnow_address(m);
    cyw_check(wlan_read_count(&c));
    printf("I am %02x%02x%02x%02x%02x%02x, heard %lu frames and %lu broken ones, acknowledged %lu, "
           "%lu came again, %lu with a wrong key, %lu lost\n",
           m[0], m[1], m[2], m[3], m[4], m[5], c.good, c.bad, c.acknowledged, c.again, c.wrong_key,
           espnow_lost);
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

static bool address(const char *s, uint8_t to[6]) {
    unsigned long long v = strtoull(s, NULL, 16);
    for (int i = 0; i < 6; i++)
        to[i] = v >> (40 - 8 * i);
    return strcspn(s, " ") == 12;
}

static void command(char *line) {
    char *rest = line[0] && line[1] ? line + 2 : "";
    switch (line[0]) {
    case 'a':
        send(espnow_all, rest);
        return;
    case 't': {
        uint8_t to[6];
        if (!address(rest, to) || !rest[12])
            break;
        send(to, rest + 13);
        return;
    }
    case 'k': {
        uint8_t to[6];
        uint32_t n = strlen(rest);
        if (!address(rest, to) || (n != 12 && n != 12 + 1 + 16 + 1 + 16))
            break;
        const uint8_t *keys = n > 12 ? (const uint8_t *)rest + 13 : NULL;
        printf(espnow_key(to, keys, keys ? keys + 17 : NULL) ? "%s\n" : "no place left\n",
               keys ? "encrypted" : "not encrypted");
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
    printf("a TEXT, t ADDRESS TEXT, c CHANNEL, k ADDRESS PMK LMK, s\n");
}

int main(void) {
    stdio_init_all();
    espnow_start(1);
    char line[300];
    for (uint32_t n = 0;;) {
        espnow_t m;
        while (espnow_receive(&m)) {
            printf("%02x%02x%02x%02x%02x%02x %d dBm%s, %d bytes: ", m.from[0], m.from[1],
                   m.from[2], m.from[3], m.from[4], m.from[5], m.dbm, m.proven ? ", encrypted" : "",
                   m.bytes);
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
