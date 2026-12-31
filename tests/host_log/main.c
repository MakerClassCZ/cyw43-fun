// The host side of tests/check.c: named calls, cyw_print_log() and cyw_check(). Read it on the USB
// port.
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "check.h"
#include "check_bt.h"

int api_test(void);

static void up(void) {
    cyw_check(cyw_up());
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
    static const uint8_t mhz[] = {24, 72, 120, 48, 120};
    for (int i = 0; i < 5; i++) {  // the last one before the start
        int e1 = cyw_bt_set_mhz(mhz[i]);
        if (i == 4) {
            up();
            cyw_print_log();
        }
        cyw_check(check_bt_cycles_in_ms(100, &a));
        cyw_check(check_bt_primes(3, 1000, &b));
        printf("Bluetooth CPU at %u MHz: %s, %lu cycles in 100 ms\n", mhz[i],
               !e1 && b == 167 && a / 100500 < mhz[i] && a / 99500 >= mhz[i] ? "ok" : "WRONG", a);
    }
    cyw_check(cyw_bt_set_mhz(48));
    printf("Bluetooth CPU at 121 MHz: %s\n", cyw_strerror(cyw_bt_set_mhz(121)));
    for (int i = 0; i < 2; i++) {
        cyw_check(cyw_wifi_set_mhz(i ? 96 : 192));
        printf("the programs are gone: %s\n", cyw_strerror(check_bt_negative(5, &n)));
        cyw_check(cyw_run(&check));
        cyw_check(cyw_run(&check_bt));
        if (!i) {  // 192 MHz: 90 ms exceeds one SysTick period, 5 s used to overflow
            uint32_t n_ticks, elapsed;
            cyw_check(check_count_ticks(90000, 405, &n_ticks));
            cyw_set_timeout(&check, 6000);
            cyw_check(check_delay_us(5000000, &elapsed));
            cyw_set_timeout(&check, 1000);
            printf("192 MHz timer and delay: %s (%lu ticks, %lu us)\n",
                   n_ticks == 4 && elapsed >= 5000000 && elapsed < 5001000 ? "ok" : "WRONG",
                   n_ticks, elapsed);
        }
        cyw_print_log();
    }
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
