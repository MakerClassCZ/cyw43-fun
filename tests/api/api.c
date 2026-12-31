// Calls with structures and arrays, shared variables, errors. Built twice, for cyw_host and for cyw_wifi.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#ifdef API_WIFI
#include "wcalls.h"
#define P(x) wcalls##x
#else
#include "calls_own.h"
#include "check_bt.h"
#define P(x) calls_own##x
#endif

static int bad;

static void ok(const char *what, bool good, int32_t info) {
    bad += !good;
    printf("%s %s (%ld)\n", good ? "ok  " : "FAIL", what, info);
}

int api_test(void) {
    const cyw_program_t *p = &P();
    uint32_t n = 0;
    bad = 0;
    ok("a call before cyw_run()", P(_slow)(1, &n) == CYW_E_NOT_RUNNING, 0);
    ok("a variable before cyw_run()", P(_read_count)(&n) == CYW_E_NOT_RUNNING, 0);
    ok("nothing to wait for", cyw_ready(p) && cyw_wait(p, 10) == CYW_E_NOT_RUNNING, 0);
    int e = cyw_run(p);
    ok("run", !e, e);
    if (e)
        return bad;

    question_t q = {200, 40000000, "abcdefghijklmnopqrst", 7.5f}, last;
    answer_t a = {0};
    int r = 0;
    e = P(_get)(&q, &a, &r);
    ok("structures", !e && a.sum == 8000000007ull && a.minus == -200 && r == 40000000 && !memcmp(a.text + 1, "tsrqponmlkjihgfedcba", 20), e);
    ok("results not wanted", !P(_get)(&q, NULL, NULL), 0);
    static int16_t in[WORDS], out[WORDS];
    for (int i = 0; i < WORDS; i++)
        in[i] = i * 37;
    e = P(_twice)(in, out, 5);
    int wrong = 0;
    for (int i = 0; i < WORDS; i++)
        wrong += out[i] != (int16_t)(2 * in[i] + 5);
    ok("arrays", !e && !wrong, wrong);
    uint8_t few[13] = {9, 8, 7, 100, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    uint32_t low, high;
    ok("two results", !P(_minmax)(few, &low, &high) && low == 3 && high == 100, low);

    e = P(_rom_crypto)(&n);
    ok("ROM: CRC32, MD5, SHA-1, SHA-256, AES", !e && !n, e ? e : (int)n);
    ok("no bus errors so far", !cyw_bus_error(), 0);
    uint32_t t1 = time_us_32();
    for (int i = 0; i < 200; i++)
        P(_minmax)(few, &low, &high);
    uint32_t t2 = time_us_32();
    for (int i = 0; i < 200; i++)
        P(_read_count)(&n);
    printf("     a call %lu us, a variable %lu us\n", (t2 - t1) / 200, (time_us_32() - t2) / 200);
    int8_t small;
    bool flag;
    float half;
    e = P(_read_count)(&n) | P(_read_small)(&small) | P(_read_flag)(&flag) | P(_read_half)(&half) | P(_read_last)(&last);
    ok("variables", !e && n == 7 && small == -3 && !flag && half == 0.5f && last.number == q.number && last.kind == 200, n);
    e = P(_write_small)(-100) | P(_write_flag)(true) | P(_write_half)(-1.25f) | P(_write_count)(70);
    e |= P(_read_small)(&small) | P(_read_flag)(&flag) | P(_read_half)(&half) | P(_read_count)(&n);
    ok("written and read", !e && small == -100 && flag && half == -1.25f && n == 70, e);

    answer_t two[2] = {{.sum = 11}, {.sum = 22}}, all[LINES];
    e = P(_write_lines)(3, 2, two) | P(_read_lines)(0, LINES, all);
    ok("part of an array", !e && !all[2].sum && all[3].sum == 11 && all[4].sum == 22 && !all[5].sum, e);
    ok("outside of the array", P(_read_lines)(7, 2, all) == CYW_E_RANGE && P(_write_lines)(9, 0, two) == CYW_E_RANGE && P(_read_lines)(1, ~0u, all) == CYW_E_RANGE && !P(_read_lines)(LINES, 0, all), 0);
    static uint8_t want[1001], got[1001];
    wrong = 0;
    for (uint32_t i = 0; i < 400; i++) {  // odd places and lengths, the neighbours stay as they are
        uint32_t from = i * 7 % 900, len = i % 101;
        uint8_t part[101];
        for (uint32_t k = 0; k < len; k++)
            want[from + k] = part[k] = i * 13 + k;
        wrong += P(_write_bytes)(from, len, part) != 0;
        wrong += P(_read_bytes)(from, len, got) != 0 || memcmp(got, part, len);
    }
    uint32_t sum = 0, there = 0;
    for (int i = 0; i < 1001; i++)
        sum += want[i] * (i + 1);
    e = P(_check_bytes)(&there) | P(_read_bytes)(0, 1001, got);
    ok("odd places", !e && !wrong && sum == there && !memcmp(got, want, 1001), wrong);

    P(_slow_start)(100);
    bool early = cyw_ready(p);
    ok("a time limit of its own", !early && cyw_wait(p, 10) == CYW_E_TIMEOUT, early);
    ok("a call too early", P(_get)(&q, &a, &r) == CYW_E_BUSY && P(_slow_start)(1) == CYW_E_BUSY, 0);
    ok("the wait of another function", P(_get_wait)(&a, &r) == CYW_E_NOT_STARTED, 0);
    e = P(_slow_wait)(&n);
    ok("the first one still ends", !e && n == 100, e);
    ok("nothing left to collect", P(_slow_wait)(&n) == CYW_E_NOT_STARTED, 0);
    P(_wait_go_start)();
    sleep_ms(50);
    P(_write_go)(1);
    ok("volatile", !P(_wait_go_wait)(&n) && n >= 48 && n <= 53, n);
    cyw_set_timeout(p, 20);
    e = P(_slow)(60, &n);
    cyw_set_timeout(p, 0);
    ok("cyw_set_timeout()", e == CYW_E_TIMEOUT && !P(_slow_wait)(&n) && n == 60 && !P(_slow)(1200, &n), e);
    cyw_set_timeout(p, 1000);
    uint32_t t = time_us_32();
    for (int i = 0; i < 100; i++)
        P(_check_bytes)(NULL);
    printf("     a call takes %lu us", (time_us_32() - t) / 100);
    t = time_us_32();
    for (int i = 0; i < 100; i++)
        P(_get)(&q, &a, &r);
    printf(", with structures %lu us\n", (time_us_32() - t) / 100);

    answer_t some[8];
    e = P(_make)(100, 3, &n);
    ok("queue", !e && n == 3 && P(_pop_jobs)(some, 2) == 2 && some[0].sum == 100 && some[1].sum == 101 && some[1].minus == -1, n);
    e = P(_make)(200, 6, &n);  // one is left, so 4 fit
    uint32_t lost = 0;
    P(_lost_jobs)(&lost);
    int k = P(_pop_jobs)(some, 8);
    ok("queue is full, goes round", !e && n == 4 && lost == 2 && k == 5 && some[0].sum == 102 && some[4].sum == 203, k);
    ok("queue is empty", P(_pop_jobs)(some, 8) == 0 && P(_pop_jobs)(some, 0) == 0, 0);
    // The queue is empty at slot 1 of 6. Move to slot 5 so the next batch wraps.
    e = P(_make)(300, 4, &n);
    ok("advance queue", !e && n == 4 && P(_pop_jobs)(some, 4) == 4, e);
    e = P(_make)(400, 3, &n);
    k = P(_pop_start_jobs)(some, 8);
    ok("up to the end of the ring", !e && k == 1, k);
    ok("no overlapping pops", P(_pop_start_jobs)(some, 1) == CYW_E_BUSY &&
       P(_pop_jobs)(some, 1) == CYW_E_BUSY, 0);
#ifndef API_WIFI
    ok("start the other CPU during a pop", !cyw_run(&check_bt), 0);
#endif
    k = P(_pop_finish_jobs)();
    ok("finish after another bus access", k == 1 && some[0].sum == 400 && cyw_pop_ready(), k);
    k = P(_pop_start_jobs)(some, 8);
    t = time_us_32();
    while (!cyw_pop_ready() && time_us_32() - t < 100000) {
    }
    ok("rest after wrap", k == 2 && cyw_pop_ready() && P(_pop_finish_jobs)() == 2 &&
       some[0].sum == 401 && some[1].sum == 402 && !P(_pop_finish_jobs)(), k);
    ok("empty asynchronous pop", !P(_pop_start_jobs)(some, 8), 0);
    P(_start_ticks)(500);
    uint8_t part[64], next = 0;
    int items = 0;
    wrong = 0;
    for (uint32_t start = time_us_32(); time_us_32() - start < 1000000;) {
        k = P(_pop_odd)(part, 1 + items % 64);
        wrong += k < 0;
        for (int i = 0; i < k; i++)
            wrong += part[i] != next++;
        items += MAX(k, 0);
    }
    P(_lost_odd)(&lost);
    ok("2000 items from an interrupt", !wrong && !lost && items > 1980 && items < 2020, items);
    P(_nap)(100, &n);
    ok("sleep until 100 ticks, us", n > 49000 && n < 51000, n);
    uint32_t us[2], ms[2], here[2];
    for (int asleep = 0; asleep < 2; asleep++) {
        if (asleep)
            P(_start_ticks)(2000);
        for (int i = 0; i < 2; i++) {
            here[i] = time_us_32();
            P(_now_us)(asleep, &us[i]);
            P(_now_ms)(&ms[i]);
            if (!i)
                sleep_ms(3000);
        }
        int32_t off = (us[1] - us[0]) - (here[1] - here[0]);
        ok(asleep ? "3 s asleep, us wrong" : "3 s, us wrong", abs(off) < 5000 && abs((int)(ms[1] - ms[0]) - 3000) < 10, off);
    }

    P(_crash_start)();
    t = time_us_32();
    while (!cyw_ready(p) && time_us_32() - t < 1000000) {
    }
    ok("ready after a crash", time_us_32() - t < 100000 && P(_crash_wait)(&n) == CYW_E_FAULT, time_us_32() - t);
    ok("still a crash", P(_slow)(1, &n) == CYW_E_FAULT, 0);
    ok("variables after a crash", !P(_read_count)(&n), n);
    cyw_print_log();
    e = cyw_run(p);
    ok("starts again, with fresh variables", !e && !P(_read_count)(&n) && n == 5, n);
    e = P(_make)(500, 1, &n);
    ok("pop before stop", !e && P(_pop_start_jobs)(some, 1) == 1, e);
    ok("stop", !cyw_stop(p) && !cyw_stop(p) && P(_slow)(1, &n) == CYW_E_NOT_RUNNING, 0);
    ok("stop cancels the pop", !P(_pop_finish_jobs)(), 0);
    e = cyw_run(p);
    ok("pop before restart", !e && !P(_make)(600, 1, &n) && P(_pop_start_jobs)(some, 1) == 1, e);
    e = cyw_run(p);
    ok("restart cancels the pop", !e && !P(_pop_finish_jobs)() && !P(_pop_jobs)(some, 1), e);
    for (int i = 0; i < 3; i++) {
        e = cyw_run(p);
        ok("run", !e, e);
        e = i == 0 ? P(_overflow)(NULL) : i == 1 ? P(_null_read)(NULL) : P(_null_write)();
        ok(i ? "null pointer" : "stack overflow", e == CYW_E_FAULT, e);
        cyw_print_log();
    }
    ok("no bus errors", !cyw_bus_error(), 0);
#ifndef API_WIFI  // the MAC is in reset, that blocks the bus
    cyw_check(cyw_up());
    cyw_check(cyw_run(p));
    cyw_r32(0x18001120);
    ok("blocked bus: own access", cyw_bus_error() == CYW_E_BUS, 0);
    e = P(_minmax)(few, &low, &high);
    ok("blocked bus: a call", e == CYW_E_BUS, e);
    e = P(_read_count)(&n);
    ok("blocked bus: a variable", e == CYW_E_BUS, e);
    e = cyw_run(p);
    ok("blocked bus: cyw_run()", e == CYW_E_BUS, e);
    cyw_check(cyw_up());
    cyw_check(cyw_run(p));
    ok("cyw_up() cures it", !P(_minmax)(few, &low, &high) && low == 3 && !cyw_bus_error(), 0);
    static const char *const hangs[] = {"loop", "interrupts off", "crash", "blocked bus"};
    for (int i = 0; i < 4; i++) {
        t = time_us_32();
        e = P(_hang)(i, 200);
        if (e == CYW_E_FAULT || e == CYW_E_BUS) {  // reported at once, the reset comes later
            sleep_ms(400);
            e = P(_read_count)(&n);
        }
        printf("     %s\n", hangs[i]);
        ok("ended by the watchdog", e == CYW_E_RESET, e);
        printf("     after %lu us\n", time_us_32() - t);
        cyw_print_log();
        ok("cyw_run() after the reset", !cyw_run(p) && !P(_read_count)(&n) && n == 5, n);
    }
    e = P(_watchdog)(100);
    P(_hang_start)(0, 100);
    sleep_ms(200);
    ok("cyw_ready() after a reset", !e && cyw_ready(p) && P(_hang_wait)() == CYW_E_RESET, e);
    ok("run", !cyw_run(p) && !P(_watchdog)(100), 0);
    e = cyw_run(p);  // stops the watchdog of the last run
    sleep_ms(200);
    ok("a new program without it", !e && !P(_read_count)(&n), e);
    e = P(_watchdog)(100) | P(_watchdog)(0);
    sleep_ms(200);
    ok("watchdog off", !e && !P(_read_count)(&n), e);
#endif
    cyw_stop(p);
    printf(bad ? "API %d FAILED\n" : "API OK\n", bad);
    return bad;
}
