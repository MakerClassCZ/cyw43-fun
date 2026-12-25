// Gets web pages over HTTPS. TLS, TCP and the check of the certificate run in the Wi-Fi chip next
// to its firmware, see chip/tunnel.c. The Pico only sees plain text, see tunnel.h. Commands on USB,
// with Enter:
//   w                      joins a network, asks for its name and password; they are not stored
//   g https://host/path    gets a page and prints the beginning of it
//   s                      state
// The second visit of a server is much faster, it goes on with the old session.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "lwip/apps/sntp.h"
#include "cyw/host.h"
#include "roots.h"
#include "tls_chip.h"  // made from chip/tunnel.c
#include "tunnel.h"

enum { SHOW = 1000, PATIENCE = 20000 };  // bytes, ms

enum { BAD_TIME = 54, BAD_NAME = 56, UNKNOWN_ROOT = 62 };  // of BearSSL

static bool on;

// ---- time and roots ----------------------------------------------------------------------------

static volatile uint32_t time_at_start;  // of the Pico, 0 = not known

void set_time(uint32_t unix_time) {  // from SNTP
    time_at_start = unix_time - to_ms_since_boot(get_absolute_time()) / 1000;
}

static uint32_t time_now(void) {
    return time_at_start ? time_at_start + to_ms_since_boot(get_absolute_time()) / 1000 : 0;
}

uint32_t tunnel_root(int t, const uint8_t name[32], uint32_t index, const uint8_t **key) {
    for (uint32_t i = 0; i < count_of(roots); i++)
        if (!memcmp(roots[i].name, name, 32) && !index--) {
            *key = roots[i].key;
            return roots[i].bytes;
        }
    return 0;
}

// ---- commands ----------------------------------------------------------------------------------

static const char *line(void) {
    static char text[400];
    for (uint32_t n = 0;;) {
        int c = getchar_timeout_us(1000);
        if (on)
            cyw_print_log();
        if ((c == '\r' || c == '\n') && n) {
            text[n] = 0;
            return text;
        }
        if (c >= ' ' && n < sizeof text - 1)
            text[n++] = c;
    }
}

static void join(void) {
    char name[33];
    if (!on) {
        if (cyw43_arch_init()) {
            printf("the Wi-Fi chip does not start\n");
            return;
        }
        cyw43_arch_enable_sta_mode();
        on = true;
    }
    printf("name: ");
    snprintf(name, sizeof name, "%s", line());
    printf("\npassword: ");
    char *password = (char *)line();
    printf("\n");
    int e = cyw43_arch_wifi_connect_timeout_ms(name, password, CYW43_AUTH_WPA2_AES_PSK, PATIENCE);
    memset(password, 0, strlen(password));
    if (e) {
        printf("not joined, error %d\n", e);
        return;
    }
    printf("joined\n");
    if (!tunnel_alive()) {
        e = tunnel_begin(&tls_chip, tls_chip_shared - cyw_wifi_base);
        printf("tunnel: %s\n", cyw_strerror(e));
    }
    if (!sntp_enabled()) {
        cyw43_arch_lwip_begin();
        sntp_setservername(0, "pool.ntp.org");
        sntp_init();
        cyw43_arch_lwip_end();
    }
}

static void explain(const status_t *s) {
    if (s->err == E_DNS)
        printf("no such name\n");
    else if (s->err == E_TLS)  // the numbers are in bearssl_ssl.h and bearssl_x509.h
        printf("TLS error %lu%s\n", s->tls_err,
               s->tls_err == BAD_NAME       ? ": the certificate is for another name"
               : s->tls_err == BAD_TIME     ? ": the certificate is too old, or not valid yet"
               : s->tls_err == UNKNOWN_ROOT ? ": the root is not in roots.h"
                                            : "");
    else if (s->err == E_CUT)
        printf("the server ended without a goodbye\n");
    else if (s->err)
        printf("error %ld of lwIP\n", s->err);
    else if (s->state != T_ENDED)
        printf("not done in time\n");
}

static void get(const char *url) {
    char host[128];
    if (!strncmp(url, "https://", 8))
        url += 8;
    uint32_t n = strcspn(url, ":/"), port = 443;
    if (!n || n >= sizeof host) {
        printf("g https://host/path\n");
        return;
    }
    memcpy(host, url, n);
    host[n] = 0;
    url += n;
    if (*url == ':')
        port = strtoul(url + 1, (char **)&url, 10);

    absolute_time_t end = make_timeout_time_ms(5000);
    while (!time_now() && !time_reached(end))
        sleep_ms(10);
    if (!time_now()) {
        printf("the time is not known, so the certificate cannot be checked\n");
        return;
    }

    static char request[600];
    int left = snprintf(
        request, sizeof request,
        "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: cyw43-fun\r\nConnection: close\r\n\r\n",
        *url ? url : "/", host);
    const char *next = request;
    absolute_time_t start = get_absolute_time();
    tunnel_options_t o = {.host = host, .port = port, .resume = true, .time = time_now()};
    int t = tunnel_open(&o);
    if (t < 0) {
        printf("no tunnel, first join a network with w\n");
        return;
    }
    end = make_timeout_time_ms(PATIENCE);
    uint32_t bytes = 0;
    while (!time_reached(end)) {
        static char text[1024];
        if (left) {
            int k = tunnel_write(t, next, left);
            if (k > 0)
                next += k, left -= k;
        }
        int k = tunnel_read(t, text, sizeof text);
        if (k < 0)
            break;
        if (k && bytes < SHOW)
            printf("%.*s", (int)MIN(k, SHOW - bytes), text);
        bytes += k;
    }
    status_t s;
    bool known = !tunnel_status(t, &s);
    uint32_t ms = absolute_time_diff_us(start, get_absolute_time()) / 1000;
    tunnel_close(t);
    printf("\n---- %lu bytes in %lu ms\n", bytes, ms);
    if (known) {
        printf("name found after %lu ms, connected after %lu, TLS %lu ms%s\n", s.ms_dns,
               s.ms_connect, s.ms_tls, s.resumed ? ", an old session" : "");
        explain(&s);
    }
}

static void state(void) {
    health_t h;
    if (!on || !tunnel_alive() || tunnel_health(&h)) {
        printf("the tunnel does not run\n");
        return;
    }
    printf("the chip has %lu bytes free, %lu of the stack were never used, %lu packets lost\n",
           cyw_wifi_free(), h.stack_left, h.lost);
}

int main(void) {
    stdio_init_all();
    while (true) {
        const char *text = line();
        if (text[0] == 'w')
            join();
        else if (text[0] == 'g' && text[1] == ' ')
            get(text + 2);
        else if (text[0] == 's')
            state();
        else
            printf("w, g https://host/path, s\n");
    }
}
