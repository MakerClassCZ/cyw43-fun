// Lets a PC work inside the CYW43439 over USB, see python/cyw.py. Every answer starts with a
// cyw_err_t.
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/clocks.h"
#include "cyw/program.h"
#include "mon.h"  // made from mon.c

static uint8_t in(void) {
    int c;
    while ((c = getchar_timeout_us(1000000)) < 0) {
    }
    return c;
}

static uint32_t in4(void) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++)
        v |= (uint32_t)in() << (8 * i);
    return v;
}

static void out(const void *p, uint32_t n) {
    stdio_put_string(p, n, false, false);
}

static void out4(uint32_t v) {
    out(&v, 4);
}

static uint32_t buf[256];

static void bench(void) {  // 384 KB through the bus, twice
    uint32_t w = 0, r = 0, bad = 0, x = 1, y = 1;
    cyw_halt();
    for (uint32_t a = 0x10000; a < 0x70000; a += sizeof buf) {
        for (int i = 0; i < 256; i++) {
            x = x * 1664525 + 1013904223;
            buf[i] = x;
        }
        uint32_t t = time_us_32();
        cyw_write(a, buf, sizeof buf);
        w += time_us_32() - t;
    }
    for (uint32_t a = 0x10000; a < 0x70000; a += sizeof buf) {
        uint32_t t = time_us_32();
        cyw_read(a, buf, sizeof buf);
        r += time_us_32() - t;
        for (int i = 0; i < 256; i++) {
            y = y * 1664525 + 1013904223;
            bad += buf[i] != y;
        }
    }
    out4(0);
    out4(clock_get_hz(clk_sys));
    out4(w);
    out4(r);
    out4(bad);
}

int main(void) {
    stdio_init_all();
    bool up = false;
    const cyw_program_t *now = &mon;
    for (;;) {
        uint8_t c = in();
        if (c == '?') {
            out4(0);
            out4(0x33575943);
            out4(mon_ops);
            out4(mon_samples);
        }  // "CYW3"
        else if (c == 'U') {
            uint32_t mhz = in4(), t = time_us_32();
            cyw_down();
            int e = cyw_wifi_set_mhz(mhz);
            if (!e)
                e = cyw_up();
            up = !e;
            now = &mon;
            if (up)
                e = cyw_run(&mon);
            out4(e);
            out4(time_us_32() - t);
        } else if (c == 'D') {
            cyw_down();
            up = false;
            out4(0);
        } else if (c == 'B')
            reset_usb_boot(0, 0);
        else if (!up) {  // eat the arguments, or they would be taken for commands
            int n = c == 'R' ? 5 : c == 'W' ? 9 : c == 'r' ? 8 : c == 'c' ? 24 : 0;
            if (c == 'w' || c == 'l') {
                if (c == 'w')
                    in4();
                n = in4();
            }
            while (n-- > 0)
                in();
            out4(CYW_E_NO_CHIP);
            if (c == 'c')
                out4(0);  // calls always return a word, even on error
        } else if (c == 'R') {
            uint32_t a = in4();
            uint32_t v = in() == 2 ? cyw_r16(a) : cyw_r32(a);
            int e = cyw_bus_error();
            out4(e);
            if (!e)
                out4(v);
        } else if (c == 'W') {
            uint32_t a = in4();
            uint8_t s = in();
            uint32_t v = in4();
            if (s == 2)
                cyw_w16(a, v);
            else
                cyw_w32(a, v);
            out4(cyw_bus_error());
        } else if (c == 'r') {
            uint32_t a = in4(), n = in4();
            out4(0);
            while (n) {
                uint32_t k = MIN(n, sizeof buf);
                cyw_read(a, buf, k);
                out(buf, k);
                a += k;
                n -= k;
            }
            out4(cyw_bus_error());  // after the data, it is not known before
        } else if (c == 'w' || c == 'l') {  // memory, or a whole program that then starts
            uint32_t a = c == 'w' ? in4() : 0, n = in4();
            if (c == 'l') {
                cyw_halt();
                now = &cyw_image;
            }
            while (n) {
                uint32_t k = MIN(n, sizeof buf);
                for (uint32_t i = 0; i < k; i++)
                    ((uint8_t *)buf)[i] = in();
                cyw_write(a, buf, k);
                a += k;
                n -= k;
            }
            int e = cyw_bus_error();
            out4(e || c == 'w' ? e : cyw_go());
        } else if (c == 'c') {
            uint32_t a[6];
            for (int i = 0; i < 6; i++)
                a[i] = in4();
            uint32_t v = 0;
            int e = cyw_call(now, a[0], a[1], a[2], a[3], a[4], &v, a[5]);
            out4(e);
            out4(v);
        } else if (c == 'x') {
            cyw_box_t b = cyw_box(now);
            cyw_bus_error();  // not for the next command
            out4(0);
            out(&b, sizeof b);
        } else if (c == 'T')
            bench();
    }
}
