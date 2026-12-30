// Exchanges messages with nRF24L01+ modules. Commands on USB, with Enter:
//   c 44             channel, 0 to 83: 2400 MHz + channel
//   r 1              data rate: 0 = 1 Mb/s, 1 = 2 Mb/s, 2 = 250 kb/s
//   l 32             fixed payload length, 0 = dynamic
//   a 1Node          my address: from now on it receives and acknowledges
//   t 2Node hello    sends this to an address, up to 15 times until it is acknowledged
//   p 0              power in dBm, -4 to 10
//   s                state
// An address is 3 to 5 characters, or hexadecimal as in RF24: 0xF0F0F0F0E1. Both sides need the
// same length. It sends nothing before `a` or `t`. Only use a channel and power that are allowed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "nrf24.h"

static uint32_t channel = 44, rate = NRF24_1M, fixed;
static int power = -4;

static void restart(void) {
    int result;
    cyw_check(nrf24_start(channel, rate, power, &result));
    printf("channel %lu, %s, %d dBm: %s\n", channel,
           rate == NRF24_1M   ? "1 Mb/s"
           : rate == NRF24_2M ? "2 Mb/s"
                              : "250 kb/s",
           power, cyw_strerror(result));
}

// Reads an address and returns its length, 0 = not an address
static uint32_t address(char **line, uint8_t a[5]) {
    char *s = *line + strspn(*line, " ");
    uint32_t n = strcspn(s, " ");
    *line = s + n + (s[n] == ' ');
    if (n > 2 && s[0] == '0' && s[1] == 'x') {
        uint64_t v = strtoull(s, NULL, 16);
        n = (n - 2) / 2;
        for (uint32_t i = 0; i < 5; i++)
            a[i] = v >> 8 * i;
    } else
        memcpy(a, s, n < 5 ? n : 5);
    return n < 3 || n > 5 ? 0 : n;
}

static void print_text(const uint8_t *data, uint32_t length) {
    for (uint32_t i = 0; i < length; i++)
        putchar(data[i] >= ' ' && data[i] < 127 ? data[i] : '.');
}

static void show(const nrf24_packet_t *p) {
    printf("%lu.%03lu s  %4ld dBm %s ", p->ms / 1000, p->ms % 1000, p->dbm,
           p->answered ? "acknowledged" : "");
    for (int i = 0; i < p->length; i++)
        printf("%02x", p->data[i]);
    printf("  ");
    print_text(p->data, p->length);
    printf("\n");
}

static void send(char *line) {
    nrf24_message_t m = {.tries = 15, .delay_us = 1500};
    uint32_t width = address(&line, m.to), n = strlen(line);
    if (!width) {
        printf("an address has 3 to 5 bytes\n");
        return;
    }
    cyw_check(nrf24_write_width(width));
    memcpy(m.data, line, n < 32 ? n : 32);
    m.length = fixed ? fixed : n < 32 ? n : 32;
    nrf24_sent_t r;
    cyw_check(nrf24_send(&m, &r));
    printf("%s, %lu times on the air", r.ok ? "acknowledged" : "no answer", r.tries);
    if (r.length) {
        printf(", with the answer ");
        print_text(r.data, r.length);
    }
    printf("\n");
}

static void command(char *line) {
    char *rest = line + 1;
    uint32_t v = strtoul(rest, NULL, 10);
    switch (line[0]) {
    case 'c':
        if (v > 83)
            break;
        channel = v;
        restart();
        return;
    case 'r':
        if (v > 2)
            break;
        rate = v;
        restart();
        return;
    case 'p': {
        int dbm = atoi(rest);
        power = dbm < -4 ? -4 : dbm > 10 ? 10 : dbm;
        restart();
        return;
    }
    case 'l':
        if (v > 32)
            break;
        fixed = v;
        cyw_check(nrf24_write_fixed(fixed));
        printf(fixed ? "payload of %lu bytes\n" : "dynamic length\n", fixed);
        return;
    case 'a': {
        uint8_t a[5] = {0};
        uint32_t width = address(&rest, a);
        if (!width)
            break;
        cyw_check(nrf24_write_pipes(0));
        cyw_check(nrf24_write_width(width));
        cyw_check(nrf24_write_address(0, 5, a));  // pipe 0
        cyw_check(nrf24_write_pipes(1));
        printf("listening\n");
        return;
    }
    case 't':
        send(rest);
        return;
    case 's': {
        nrf24_count_t n;
        cyw_check(nrf24_read_count(&n));
        printf("%lu good packets, %lu bad, %lu repeated, %lu acknowledged, %lu sent\n", n.good,
               n.bad, n.twice, n.acks, n.sent);
        return;
    }
    }
    printf("c CHANNEL, r RATE, l LENGTH, a ADDRESS, t ADDRESS TEXT, p DBM, s\n");
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_wifi_set_mhz(160));  // the receiver needs all of it
    cyw_check(cyw_run(&nrf24));
    restart();
    char line[128];
    for (uint32_t n = 0;;) {
        nrf24_packet_t p;
        int k = nrf24_pop_packets(&p, 1);
        if (k < 0)
            cyw_check(k);
        if (k > 0)
            show(&p);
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
