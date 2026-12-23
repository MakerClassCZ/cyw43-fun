// A program next to Wi-Fi, driven by tests/beside.py over USB, one letter a command. TCP port 5001 for speed: the first
// byte D = the board swallows data, U = it sends without end.
#include <stdio.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "pico/cyw43_arch.h"
#include "hardware/sync.h"
#include "lwip/tcp.h"
#include "cyw/program.h"
#include "echo.h"

static uint8_t junk[TCP_MSS];

static void push(struct tcp_pcb *p) {
    while (tcp_sndbuf(p) >= TCP_MSS && tcp_sndqueuelen(p) < TCP_SND_QUEUELEN - 2 && tcp_write(p, junk, TCP_MSS, 0) == ERR_OK) {
    }
    tcp_output(p);
}

static err_t on_sent(void *mode, struct tcp_pcb *p, u16_t n) {
    if ((uintptr_t)mode == 'U')
        push(p);
    return ERR_OK;
}

static err_t on_recv(void *mode, struct tcp_pcb *p, struct pbuf *b, err_t e) {
    if (!b) {
        tcp_arg(p, NULL);
        if (tcp_close(p) != ERR_OK) {
            tcp_abort(p);
            return ERR_ABRT;
        }
        return ERR_OK;
    }
    if (!mode)
        tcp_arg(p, mode = (void *)(uintptr_t) * (char *)b->payload);
    tcp_recved(p, b->tot_len);
    pbuf_free(b);
    return on_sent(mode, p, 0);
}

static err_t on_accept(void *a, struct tcp_pcb *p, err_t e) {
    if (e || !p)
        return ERR_VAL;
    tcp_arg(p, NULL);
    tcp_recv(p, on_recv);
    tcp_sent(p, on_sent);
    return ERR_OK;
}

int api_test(void);

static int bad;

static void ok(const char *what, bool good, int32_t info) {
    bad += !good;
    printf("%s %s (%ld)\n", good ? "ok  " : "FAIL", what, info);
}

static int rssi(void) {
    int32_t v = 0;
    cyw43_wifi_get_rssi(&cyw43_state, &v);
    return v;
}

static int found;

static int on_scan(void *a, const cyw43_ev_scan_result_t *r) {
    found++;
    return 0;
}

static int networks(void) {
    cyw43_wifi_scan_options_t o = {0};
    found = 0;
    cyw43_wifi_scan(&cyw43_state, &o, NULL, on_scan);
    sleep_ms(200);
    while (cyw43_wifi_scan_active(&cyw43_state))
        sleep_ms(10);
    return found;
}

static void basics(void) {
    uint32_t before = cyw_wifi_free(), t = time_us_32(), v = 0, w[4];
    int e = cyw_run(&echo);
    ok("start, us", !e, time_us_32() - t);
    cyw_check(e);
    printf("     at 0x%lx, %lu bytes; free before %lu, now %lu\n", cyw_wifi_base, echo.total, before, cyw_wifi_free());
    e = echo_add(3, 4, &v);
    ok("call", !e && v == 7, e);
    float f = 0;
    e = echo_half(5, &f);
    ok("float", !e && f == 2.5f, e);
    echo_read_table(0, 4, w);
    ok("read a variable", w[0] == 10 && w[3] == 40, w[0]);
    static uint8_t a[5003], b[5003];
    for (int i = 0; i < 5003; i++)
        a[i] = i * 7 ^ i >> 5;
    echo_write_big(4000, 5003, a);
    echo_read_big(4000, 5003, b);
    ok("write and read 5003 bytes", !memcmp(a, b, 5003), 0);
    uint32_t top = 0, sum = 0;
    for (int i = 0; i < 300; i++) {
        t = time_us_32();
        e |= echo_add(i, 1, &v);
        t = time_us_32() - t;
        sum += t;
        top = MAX(top, t);
    }
    ok("300 calls", !e && v == 300, e);
    printf("     a call takes %lu us, at most %lu\n", sum / 300, top);
    t = time_us_32();
    e = echo_primes(0, 100000, &v);
    ok("primes, us", !e && v == 9592, time_us_32() - t);
    uint32_t c0, c1, n0, n1, m0, m1;
    echo_cycles(&c0);
    echo_read_ticks(&n0);
    echo_read_loop_passes(&m0);
    sleep_ms(1000);
    echo_cycles(&c1);
    echo_read_ticks(&n1);
    echo_read_loop_passes(&m1);
    ok("every 50 ms in cyw_loop()", m1 - m0 >= 15 && m1 - m0 <= 21, m1 - m0);
    ok("100 ticks in a second", n1 - n0 >= 98 && n1 - n0 <= 102, n1 - n0);
    printf("     %lu kHz\n", (c1 - c0) / 1000);
    cyw_print_log();
}

static void crashes(void) {
    uint32_t v;
    uint32_t before = 0;
    for (int i = 0; i < 10; i++) {
        cyw_check(cyw_run(&echo));
        cyw_print_log();
        int e = i % 5 == 0 ? echo_bad_read(0x30000000, &v) : i % 5 == 1 ? echo_bad_write(0x100000) : i % 5 == 2 ? echo_bad_jump() : i % 5 == 3 ? echo_deep(200, &v) : echo_null(4, &v);
        cyw_print_log();
        ok("crash is reported", e == CYW_E_FAULT, e);
        uint8_t mac[6] = {0};  // asked from the firmware
        int r = cyw43_wifi_get_mac(&cyw43_state, CYW43_ITF_STA, mac);
        r = r ? r : cyw43_ioctl(&cyw43_state, CYW43_IOCTL_GET_CHANNEL, 12, (uint8_t[12]){0}, CYW43_ITF_STA);
        ok("Wi-Fi goes on", !r, r);
        cyw_stop(&echo);
        uint32_t now = cyw_wifi_free();
        if (i == 4)
            before = now;
    }
    ok("all memory is back", abs((int)(cyw_wifi_free() - before)) < 4000, cyw_wifi_free() - before);
    for (int i = 0; i < 20; i++) {
        cyw_check(cyw_run(&echo));
        cyw_check(echo_add(i, 1, &v));
        bad += v != i + 1;
        cyw_stop(&echo);
    }
    ok("20 starts", true, cyw_wifi_free() - before);
    ok("start again", cyw_run(&echo) == CYW_OK, 0);
}

static void line(char *to, int size) {
    for (int n = 0;;) {
        int c = getchar_timeout_us(10000000);
        if (c < 0 || c == '\n') {
            to[n] = 0;
            return;
        }
        if (n < size - 1)
            to[n++] = c;
    }
}

int main(void) {
    stdio_init_all();
    static struct tcp_pcb *server;
    bool on = false;
    for (;;) {
        int c = getchar_timeout_us(1000);
        if (on)
            cyw_print_log();
        if (c == '=')
            printf("SYNC\n");
        if (c == '0')
            ok("not before cyw43_arch_init()", cyw_run(&echo) == CYW_E_NO_WIFI, 0);
        if (c == 'i' && !on) {
            int e = cyw43_arch_init_with_country(CYW43_COUNTRY('C', 'Z', 0));
            ok("cyw43_arch_init", !e, e);
            bool early = !e && !cyw_wifi_free() && !cyw_r32(0) && cyw_bus_error() == CYW_E_BUS && !cyw_bus_error();
            ok("an access before the chip is on", early, 0);
            on = !e;
            cyw43_arch_enable_sta_mode();
        }
        if (c == 'R' || c == 'W' || c == 'P') {  // R address, P address by the chip's CPU, W address value, in hex
            char t[40];
            line(t, sizeof t);
            char *q;
            uint32_t a = strtoul(t, &q, 16);
            if (c == 'W')
                cyw_w32(a, strtoul(q, NULL, 16));
            else if (c == 'R')
                printf("%08lx\n", cyw_r32(a));
            else {  // as the CPU sees it
                uint32_t v = 0;
                echo_bad_read(a, &v);
                printf("%08lx\n", v - 1);
            }
        }
        if (c == 'm') {
            uint32_t a = cyw_r32(0x16000), b[2];
            printf("magic %lx used %lu overhead %lu total %lu program %lu\n", cyw_r32(0x1b40), cyw_r32(0x414), cyw_r32(0x448), cyw_r32(0x3f4), echo.total);
            for (int i = 0; a && i < 20; i++) {
                cyw_read(a, b, 8);
                printf("free %lx: %lu, r32 %lu, next %lx\n", a, b[0], cyw_r32(a), b[1]);
                a = b[1];
            }
        }
        if (c == 'n')
            ok("networks", networks() > 0, found);
        if (c == 'a')
            bad += api_test();
        if (c == 'b')
            basics();
        if (c == 'c')
            crashes();
        if (c == 'j') {
            char name[33], key[65];
            line(name, sizeof name);
            line(key, sizeof key);
            int e = cyw43_arch_wifi_connect_timeout_ms(name, key, CYW43_AUTH_WPA2_AES_PSK, 20000);
            memset(key, 0, sizeof key);
            ok("join", !e, e);
            if (!e && !server) {
                cyw43_arch_lwip_begin();
                struct tcp_pcb *p = tcp_new();
                tcp_bind(p, IP_ADDR_ANY, 5001);
                server = tcp_listen(p);
                tcp_accept(server, on_accept);
                cyw43_arch_lwip_end();
            }
            printf("ip %s rssi %d\n", ip4addr_ntoa(netif_ip4_addr(netif_list)), rssi());
        }
        if (c == 's') {
            uint32_t v[5];
            echo_read_seen(&v[0]);
            echo_read_answered(&v[1]);
            echo_read_dropped(&v[2]);
            echo_read_idle_passes(&v[3]);
            printf("seen %lu answered %lu dropped %lu passes %lu free %lu\n", v[0], v[1], v[2], v[3], cyw_wifi_free());
        }
        if (c == 'x') {
            cyw_stop(&echo);
            printf("stopped\n");
        }
        if (c == 'r')
            ok("start", cyw_run(&echo) == CYW_OK, 0);
        if (c == 'p')
            echo_primes_start(0, 3000000);
        if (c == 'z') {  // the Pico does nothing for 3 s
            printf("asleep\n");
            stdio_flush();
            sleep_ms(50);
            uint32_t s = save_and_disable_interrupts();
            busy_wait_us(3000000);
            restore_interrupts(s);
            printf("awake\n");
        }
        if (c == 'B')
            reset_usb_boot(0, 0);
        if (c > ' ' && c != 'p')
            printf(bad ? "END %d FAILED\n" : "END OK\n", bad);
    }
}
