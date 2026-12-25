// ESP-NOW between a Pico W and ESP32 boards. Shows every message it hears. Commands on USB, with
// Enter:
//   a hello                 sends this to everybody
//   t aabbccddeeff hello    to one board, and says if it was acknowledged
//   c 6                     channel, 1 to 13, without a network
//   w NAME PASSWORD         joins a Wi-Fi network; from then on its channel is used
//   s                       my address
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "espnow.h"

static void address(void) {
    uint8_t m[6];
    cyw43_wifi_get_mac(&cyw43_state, CYW43_ITF_STA, m);
    printf("I am %02x%02x%02x%02x%02x%02x, IP %s, %lu messages lost\n", m[0], m[1], m[2], m[3],
           m[4], m[5], ip4addr_ntoa(netif_ip4_addr(netif_default)), espnow_lost);
}

static void send(const uint8_t to[6], const char *text) {
    uint32_t t = time_us_32();
    int e = espnow_send(to, text, strlen(text));
    t = time_us_32() - t;
    printf("%s, %lu us\n",
           e == ESPNOW_NO_ACK    ? "no answer"
           : e == ESPNOW_TIMEOUT ? "the firmware does not answer"
           : e                   ? "refused"
           : to[0] == 0xff       ? "sent"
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
    case 'w': {
        char *name = strtok(rest, " "), *password = strtok(NULL, " ");
        int e = !name ? -1
                      : cyw43_arch_wifi_connect_timeout_ms(
                            name, password, password ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_OPEN,
                            20000);
        if (e)
            printf("not connected: %d\n", e);
        else
            printf("connected, channel %lu\n", espnow_start(0));
        return;
    }
    case 's':
        address();
        return;
    }
    printf("a TEXT, t ADDRESS TEXT, c CHANNEL, w NAME PASSWORD, s\n");
}

int main(void) {
    stdio_init_all();
    if (cyw43_arch_init_with_country(CYW43_COUNTRY_WORLDWIDE))
        panic("no Wi-Fi chip");
    cyw43_arch_enable_sta_mode();
    espnow_start(1);
    char line[300];
    for (uint32_t n = 0;;) {
        espnow_t m;
        while (espnow_receive(&m)) {
            printf("%02x%02x%02x%02x%02x%02x %d dBm, %d bytes: ", m.from[0], m.from[1], m.from[2],
                   m.from[3], m.from[4], m.from[5], m.dbm, m.bytes);
            for (int i = 0; i < m.bytes; i++)
                putchar(m.data[i] >= ' ' && m.data[i] < 127 ? m.data[i] : '.');
            putchar('\n');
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
