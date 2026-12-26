// A sniffer for two channels of IEEE 802.15.4 (Thread, Zigbee) at the same time, 10 MHz apart: 15
// and 17, or 20 and 22. Every frame with a good checksum goes to USB as a line of text, and
// wireshark.py on the PC gives them to Wireshark. It never sends. For one channel see
// examples/sniffer.
//
// Lines from the PC: c 20 = channels 20 and 22; 11 to 24. To the PC:
//   F channel microseconds dBm hex            a frame; the time is that of its end
//   N channel good bad late lost              every second for each channel: bad = wrong checksum,
//                                             late = the chip was too slow for them, lost = the PC
//                                             was, on both channels together
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "dual_radio.h"  // made from radio.c

static int dbm(uint32_t level) {  // compared with examples/sniffer on the same board
    return lroundf(10 * log10f(level + 1) - 136);
}

static void show(uint32_t channel, const heard_t *h) {
    // One write for each line: a printf() for each byte is too slow for two busy channels
    static char s[300];
    int n = sprintf(s, "F %lu %lu %d ", channel + 2 * h->upper, h->us, dbm(h->level));
    for (int i = 1; i <= h->data[0]; i++) {
        s[n++] = "0123456789abcdef"[h->data[i] >> 4];
        s[n++] = "0123456789abcdef"[h->data[i] & 15];
    }
    s[n++] = '\n';
    fwrite(s, 1, n, stdout);
}

static void start(uint32_t channel) {
    int result;
    cyw_check(dual_radio_start(channel, &result));
    cyw_check(result);
}

int main(void) {
    stdio_init_all();
    uint32_t channel = 20, lost = 0;
    cyw_check(cyw_wifi_set_mhz(160));  // the PSM needs it to split the channels
    cyw_check(cyw_run(&dual_radio));
    start(channel);
    char line[16] = "";
    absolute_time_t next = make_timeout_time_ms(1000);
    static heard_t h[8];
    for (uint32_t n = 0;;) {
        int k = dual_radio_pop_frames(h, 8);
        if (k < 0)
            cyw_check(k);
        for (int i = 0; i < k; i++)
            show(channel, &h[i]);
        if (time_reached(next)) {
            next = make_timeout_time_ms(1000);
            count_t c[2];
            cyw_check(dual_radio_read_n(0, 2, c));
            cyw_check(dual_radio_lost_frames(&lost));
            for (int i = 0; i < 2; i++)
                printf("N %lu %lu %lu %lu %lu\n", channel + 2 * i, c[i].good, c[i].bad, c[i].late,
                       lost);
        }
        cyw_print_log();
        int c = getchar_timeout_us(0);
        if (c == '\r' || c == '\n') {
            line[n] = 0;
            uint32_t to = strtoul(line + 1, NULL, 10);
            if (n && line[0] == 'c' && to >= 11 && to <= 24) {
                start(to);
                while (dual_radio_pop_frames(h, 8) > 0) {  // heard on the old channels
                }
                channel = to;
            }
            n = 0;
        } else if (c >= 0 && n < sizeof line - 1)
            line[n++] = c;
    }
}
