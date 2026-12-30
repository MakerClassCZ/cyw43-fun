// Exchanges messages with BBC micro:bits. Commands on USB, with Enter:
//   g 1              group to send to, 0 to 255; frames of all groups are received
//   n 12.5           radio send number (MakeCode)
//   t hello          radio send string (MakeCode)
//   v temp 21        radio send value (MakeCode), a name and a number
//   m hello          radio.send("hello") (MicroPython)
//   c 7              channel, 0 to 83: 2400 MHz + channel; the micro:bit starts with 7
//   p 0              power in dBm, -4 to 10
//   s                state
// It sends nothing before a command. Only use a channel and power that are allowed.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "microbit.h"

// What MakeCode puts into the data: type, time in ms (4 bytes), serial number (4), then
enum {
    NUMBER = 0,        // int32
    VALUE = 1,         // int32, length and text of the name
    STRING = 2,        // length and text
    BUFFER = 3,        // length and bytes
    DOUBLE = 4,        // double
    DOUBLE_VALUE = 5,  // double, length and text of the name
    HEAD = 9,
    TOP = 29,  // most bytes that a micro:bit receives
};

static uint32_t channel = 7, group;
static int power = -4;

static void restart(void) {
    int result;
    cyw_check(microbit_start(channel, power, &result));
    printf("channel %lu, %d dBm: %s\n", channel, power, cyw_strerror(result));
}

static void print_text(const uint8_t *s, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        putchar(s[i] >= ' ' && s[i] < 127 ? s[i] : '.');
}

static void print_number(double x) {
    printf(x == floor(x) ? "%.0f" : "%.6f", x);
}

static bool show_makecode(const uint8_t *d, uint32_t n) {
    if (n < HEAD + 1 || d[0] > DOUBLE_VALUE)
        return false;
    double x = 0;
    uint32_t at = HEAD;
    if (d[0] == NUMBER || d[0] == VALUE) {
        int32_t v;
        if (n < at + sizeof v)
            return false;
        memcpy(&v, d + at, sizeof v);
        x = v, at += sizeof v;
    } else if (d[0] == DOUBLE || d[0] == DOUBLE_VALUE) {
        if (n < at + sizeof x)
            return false;
        memcpy(&x, d + at, sizeof x);
        at += sizeof x;
    }
    if (d[0] == NUMBER || d[0] == DOUBLE) {
        printf("number ");
        print_number(x);
        printf("\n");
        return true;
    }
    if (at >= n || at + 1 + d[at] > n)
        return false;
    if (d[0] == BUFFER) {
        printf("buffer ");
        for (uint32_t i = 0; i < d[at]; i++)
            printf("%02x", d[at + 1 + i]);
    } else {
        printf(d[0] == STRING ? "string " : "value ");
        print_text(d + at + 1, d[at]);
        if (d[0] != STRING) {
            printf(" = ");
            print_number(x);
        }
    }
    printf("\n");
    return true;
}

static void show(const microbit_frame_t *f) {
    printf("%lu.%03lu s  %4d dBm  group %3u  ", f->ms / 1000, f->ms % 1000, f->dbm, f->group);
    if (f->protocol == 1 && show_makecode(f->data, f->length))
        return;
    if (f->protocol != 1)
        printf("protocol %u, ", f->protocol);
    printf("text ");
    print_text(f->data, f->length);
    printf("\n");
}

static void send(const uint8_t *data, uint32_t n) {
    uint8_t all[MICROBIT_MAX] = {0};
    int result;
    memcpy(all, data, n);
    cyw_check(microbit_send(group, all, n, &result));
    printf("sent: %s\n", cyw_strerror(result));
}

static void send_makecode(int type, const char *text, double x) {
    uint8_t d[TOP] = {0};
    uint32_t ms = to_ms_since_boot(get_absolute_time()), at = HEAD;
    int32_t v = 0;
    if (type != STRING && fabs(x) < 2e9)
        v = x;
    if (type != STRING && v != x)
        type += DOUBLE;
    d[0] = type;
    memcpy(d + 1, &ms, 4);
    if (type == NUMBER || type == VALUE)
        memcpy(d + at, &v, 4), at += 4;
    else if (type != STRING)
        memcpy(d + at, &x, 8), at += 8;
    if (text) {
        uint32_t n = strlen(text), most = type == STRING ? 19 : 8;
        d[at] = n < most ? n : most;
        memcpy(d + at + 1, text, d[at]);
    }
    send(d, sizeof d);
}

static void command(char *line) {
    char *rest = line[1] == ' ' ? line + 2 : line + 1, *end;
    uint32_t v = strtoul(rest, NULL, 10), n = strlen(rest);
    switch (line[0]) {
    case 'g':
        if (v > 255)
            break;
        group = v;
        printf("group %lu\n", group);
        return;
    case 'c':
        if (v > 83)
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
    case 'n': {
        double x = strtod(rest, &end);
        if (end == rest)
            break;
        send_makecode(NUMBER, NULL, x);
        return;
    }
    case 't':
        send_makecode(STRING, rest, 0);
        return;
    case 'v': {
        char *number = strchr(rest, ' ');
        if (!number)
            break;
        *number++ = 0;
        send_makecode(VALUE, rest, strtod(number, NULL));
        return;
    }
    case 'm':
        send((const uint8_t *)rest, n < TOP ? n : TOP);
        return;
    case 's': {
        microbit_count_t c;
        cyw_check(microbit_read_count(&c));
        printf("%lu good frames, %lu bad, %lu sent\n", c.good, c.bad, c.sent);
        return;
    }
    }
    printf("g GROUP, n NUMBER, t TEXT, v NAME NUMBER, m TEXT, c CHANNEL, p DBM, s\n");
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_wifi_set_mhz(160));  // the receiver needs all of it
    cyw_check(cyw_run(&microbit));
    restart();
    char line[128];
    for (uint32_t n = 0;;) {
        microbit_frame_t f;
        int k = microbit_pop_frames(&f, 1);
        if (k < 0)
            cyw_check(k);
        if (k > 0)
            show(&f);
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
