// The host side of tests/check.c: named calls, cyw_print_log() and cyw_check(). Read it on the USB
// port.
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "check.h"
#include "check_bt.h"

int api_test(void);

static void up(void) {
    cyw_check(cyw_up(96));
    cyw_check(cyw_run(&check));
    cyw_check(cyw_run(&check_bt));
}

int main(void) {
    stdio_init_all();
    while (!stdio_usb_connected())
        sleep_ms(10);
    sleep_ms(500);
    api_test();
    up();
    cyw_print_log();
    float f;
    int n;
    cyw_check(check_mix(1.5f, -3, true, 1000, &f));
    cyw_check(check_bt_negative(5, &n));
    printf("calls: %s\n", f == -1004 && n == -5 ? "ok" : "WRONG");
    uint32_t a, b, c, d, t0 = time_us_32();
    check_bt_now_us(&a);
    check_bt_now_ms(&c);
    sleep_ms(2500);
    uint32_t t1 = time_us_32();
    check_bt_now_us(&b);
    check_bt_now_ms(&d);
    printf("time of the Bluetooth CPU: %ld us wrong in 2.5 s, %lu ms\n", (int32_t)(b - a - (t1 - t0)), d - c);
    check_formats();
    check_bt_formats();
    cyw_print_log();
    check_many(200);
    cyw_print_log();
    printf("hang: %s\n", cyw_strerror(check_slow(1500)));
    uint32_t t = time_us_32();
    int e = check_divide(1, 0, &n);
    printf("crash: %s, noticed after %lu us\n", cyw_strerror(e), time_us_32() - t);
    up();
    t = time_us_32();
    e = check_divide(1, 0, &n);
    printf("crash: %s, noticed after %lu us\n", cyw_strerror(e), time_us_32() - t);
    cyw_print_log();
    cyw_print_log();
    check_bt_bad_jump();
    cyw_print_log();
    up();
    uint32_t v;
    check_bad_deep_start();
    printf("deep: %s\n", cyw_strerror(check_bad_deep_wait(&v)));
    cyw_print_log();
    cyw_check(check_bt_bad_write());
}
