// Pico W as a receiver for SDR programs. On the PC runs rtl_tcp.py, the work is done in stream.c.
#include "hardware/clocks.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "stream.h"

int main(void) {
#if PICO_RP2040
    set_sys_clock_khz(200000, true);  // for the filter in stream.c
#endif
    stdio_init_all();
    stdio_set_translate_crlf(&stdio_usb, false);
    cyw_check(cyw_wifi_set_mhz(160));
    cyw_check(sdr_start());
    char line[32];
    uint32_t n = 0;
    while (true) {
        int c = getchar_timeout_us(0);
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            if (n)
                sdr_line(line);
            n = 0;
        } else if (c >= 0 && n < sizeof line - 1)
            line[n++] = c;
        sdr_step();
    }
}
