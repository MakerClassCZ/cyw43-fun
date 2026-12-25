// Shows on USB what happens around one frequency: a bar for the strongest moment of each 100 ms.
// Type a number from 2400 to 2480 to listen elsewhere, in MHz.
#include <stdio.h>
#include "cyw/host.h"
#include "pico/stdlib.h"
#include "air.h"

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&air));
    int e;
    cyw_check(air_start(2437, &e));
    cyw_check(e);
    uint32_t mhz = 0;
    while (true) {
        seen_t s[16];
        int n = air_pop_seen(s, 16);
        for (int i = 0; i < n; i++) {
            int bar = 0;
            for (uint32_t v = s[i].peak; v > 8; v = v * 4 / 5)  // 2 dB a step
                bar++;
            printf("%5lu %4lu windows %.*s\n", s[i].peak, s[i].windows, bar,
                   "########################################");
        }
        cyw_print_log();
        int c = getchar_timeout_us(10000);
        if (c >= '0' && c <= '9')
            mhz = mhz * 10 + c - '0';
        else if (c >= 0 && mhz) {
            if (mhz >= 2390 && mhz <= 2500 && !air_tune(mhz, &e) && !e)
                printf("%lu MHz\n", mhz);
            mhz = 0;
        }
    }
}
