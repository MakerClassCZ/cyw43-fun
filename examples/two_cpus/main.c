#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "wifi.h"  // both made from work.c
#include "bt.h"

static uint32_t primes(uint32_t from, uint32_t to) {
    uint32_t count = 0;
    for (uint32_t x = from | 1; x < to; x += 2) {
        uint32_t d = 3;
        while (d * d <= x && x % d)
            d += 2;
        count += d * d > x;
    }
    return count;
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&wifi));
    cyw_check(cyw_run(&bt));  // now both run
    cyw_set_timeout(&wifi, 5000);
    cyw_set_timeout(&bt, 5000);
    for (uint32_t from = 1000001;; from += 60000) {
        uint32_t middle = from + 40000, end = from + 60000, a, b;

        uint32_t start = time_us_32();
        wifi_primes_start(from, middle);  // these two do not wait
        bt_primes_start(middle, end);
        cyw_check(wifi_primes_wait(&a));
        cyw_check(bt_primes_wait(&b));
        uint32_t chip_us = time_us_32() - start;

        start = time_us_32();
        uint32_t count = primes(from, end);
        uint32_t pico_us = time_us_32() - start;
        printf(
            "primes: %lu + %lu, the Pico says %lu: %s. Both CPUs of the chip %lu ms, one core of "
            "the Pico %lu ms\n",
            a, b, count, a + b == count ? "ok" : "WRONG", chip_us / 1000, pico_us / 1000);

        uint32_t sum, number;
        cyw_check(bt_fill(wifi_shared, 1000));
        cyw_check(wifi_sum(wifi_shared, 1000, &sum));
        cyw_check(bt_random(&number));
        printf("1000 words written by the Bluetooth CPU, summed by the Wi-Fi CPU: %s; random "
               "number %08lx\n",
               sum == 1499500 ? "ok" : "WRONG", number);
        cyw_print_log();
        sleep_ms(1000);
    }
}
