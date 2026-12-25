// A sniffer for IEEE 802.15.4 (Thread, Zigbee): every frame with a good checksum goes to USB as a
// line of text, and wireshark.py on the PC gives them to Wireshark. It never sends: no
// acknowledgements, no frames of its own.
//
// Lines from the PC: c 15 = channel, 11 to 26. To the PC:
//   F channel microseconds level noise hex    a frame; the time is that of its end
//   N channel good bad late lost              every second: bad = wrong checksum, late = the chip
//                                             was too slow for them, lost = the PC was
#include <stdio.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "sniffer_radio.h"  // made from ../ieee802154/radio.c

int main(void) {
    stdio_init_all();
    uint32_t channel = 15, lost = 0;
    int result;
    cyw_check(cyw_wifi_set_mhz(160));  // the receiver needs all of it
    cyw_check(cyw_run(&sniffer_radio));
    cyw_check(sniffer_radio_start(channel, 0, &result));
    cyw_check(result);
    cyw_check(sniffer_radio_write_all_too(1));  // acknowledgements too
    char line[16] = "";
    absolute_time_t next = make_timeout_time_ms(1000);
    static heard_t h[8];
    for (uint32_t n = 0;;) {
        int k = sniffer_radio_pop_frames(h, 8);
        if (k < 0)
            cyw_check(k);
        for (int i = 0; i < k; i++) {
            printf("F %lu %lu %lu %lu ", channel, h[i].us, h[i].level, h[i].noise);
            for (int j = 1; j <= h[i].data[0]; j++)
                printf("%02x", h[i].data[j]);
            printf("\n");
        }
        if (time_reached(next)) {
            next = make_timeout_time_ms(1000);
            count_t c;
            cyw_check(sniffer_radio_read_n(&c));
            cyw_check(sniffer_radio_lost_frames(&lost));
            printf("N %lu %lu %lu %lu %lu\n", channel, c.good, c.bad, c.behind, lost);
        }
        cyw_print_log();
        int c = getchar_timeout_us(0);
        if (c == '\r' || c == '\n') {
            line[n] = 0;
            uint32_t to = strtoul(line + 1, NULL, 10);
            if (n && line[0] == 'c' && to >= 11 && to <= 26) {
                cyw_check(sniffer_radio_tune(to, &result));
                cyw_check(result);
                while (sniffer_radio_pop_frames(h, 8) > 0) {  // heard on the old channel
                }
                channel = to;
            }
            n = 0;
        } else if (c >= 0 && n < sizeof line - 1)
            line[n++] = c;
    }
}
