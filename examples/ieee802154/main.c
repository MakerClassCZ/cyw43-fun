// Listens to IEEE 802.15.4 (Thread, Zigbee) and sends frames of its own. Commands on USB, with
// Enter:
//   c 15             channel, 11 to 26
//   a 1234 0001      my network and address, hexadecimal: from now on it answers what is sent there
//   t 0002 hello     sends this to a device of my network, up to 4 times until it is acknowledged
//   p 0              power in dBm, -4 to 10
//   s                state
// It sends nothing before `a`. Only use a network of your own, and a power that is allowed.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "radio.h"  // made from radio.c

static uint32_t channel = 20, pan, address;
static bool named;

static float db(uint32_t level, uint32_t noise) {  // above the noise
    return level > noise ? 10 * log10f((float)level / noise) : 0;
}

static void show(const heard_t *h) {
    static const char *const types[8] = {"beacon", "data", "ack", "command", "?", "?", "?", "?"};
    printf("%lu.%03lu s  %2.0f dB  %-7s%s ", h->ms / 1000, h->ms % 1000, db(h->level, h->noise),
           types[h->data[1] & 7], h->answered ? " answered" : "");
    for (int i = 1; i <= h->data[0]; i++)
        printf("%02x", h->data[i]);
    printf("\n");
}

static void send(uint32_t to, const char *text) {
    static uint8_t number;
    bool all = to == 0xffff;  // a broadcast is not acknowledged
    uint32_t n = strlen(text);
    if (n > 100)
        n = 100;
    uint8_t f[128] = {9 + n + 2, all ? 0x41 : 0x61, 0x88,    number++,    pan, pan >> 8,
                      to,        to >> 8,           address, address >> 8};
    memcpy(f + 10, text, n);
    sent_t r;
    int e = radio_send(f, all ? 1 : 4, true, &r);
    if (e)
        printf("%s\n", cyw_strerror(e));
    else if (r.failed)
        printf("the channel was never free\n");
    else
        printf("%s, %lu times on the air\n",
               all    ? "sent"
               : r.ok ? "acknowledged"
                      : "no answer",
               r.tries);
}

static void state(void) {
    uint32_t now[2];
    count_t n;
    cyw_check(radio_level_now(now));
    cyw_check(radio_read_n(&n));
    printf("channel %lu, now %.0f dB above the noise; %lu good frames, %lu bad, %lu answered, %lu "
           "sent\n",
           channel, db(now[0], now[1]), n.good, n.bad, n.acks, n.sent);
}

static void command(char *line) {
    char *rest = line + 1;
    int e = 0, result = 0;
    switch (line[0]) {
    case 'c': {
        uint32_t c = strtoul(rest, NULL, 10);
        if (c < 11 || c > 26)
            break;
        channel = c;
        e = radio_tune(c, &result);
        printf("channel %lu: %s\n", c, cyw_strerror(e ? e : result));
        return;
    }
    case 'a':
        pan = strtoul(rest, &rest, 16) & 0xffff;
        address = strtoul(rest, NULL, 16) & 0xffff;
        named = true;
        cyw_check(radio_write_my_pan(pan));
        cyw_check(radio_write_my_addr(address));
        cyw_check(radio_write_ack_on(1));
        printf("network %04lx, address %04lx\n", pan, address);
        return;
    case 't': {
        uint32_t to = strtoul(rest, &rest, 16) & 0xffff;
        if (!named) {
            printf("first a NETWORK ADDRESS\n");
            return;
        }
        send(to, *rest ? rest + 1 : rest);
        return;
    }
    case 'p': {
        int dbm = atoi(rest);
        dbm = dbm < -4 ? -4 : dbm > 10 ? 10 : dbm;
        cyw_check(radio_set_power(dbm));
        printf("about %d dBm\n", dbm);
        return;
    }
    case 's':
        state();
        return;
    }
    printf("c CHANNEL, a NETWORK ADDRESS, t ADDRESS TEXT, p DBM, s\n");
}

int main(void) {
    stdio_init_all();
    int result;
    cyw_check(cyw_wifi_set_mhz(160));  // the receiver needs all of it
    cyw_check(cyw_run(&radio));
    cyw_check(radio_start(channel, 0, &result));
    cyw_check(result);
    char line[128];
    for (uint32_t n = 0;;) {
        heard_t h;
        int k = radio_pop_frames(&h, 1);
        if (k < 0)
            cyw_check(k);
        if (k > 0)
            show(&h);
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
