// A Wi-Fi client without the firmware of the Wi-Fi chip: joins your WPA2 network and gets a page.
// Commands on USB, with Enter:
//   n my network            its name
//   w my password           joins. Both stay in the RAM, and nothing of the password is shown
//   p 10 1472               10 pings with 1472 bytes to the router
//   g example.com /         gets this page over HTTP
//   s                       my address, and what was on air
//   l                       leaves the network
#include <stdio.h>
#include <string.h>
#include "cyw/host.h"
#include "lwip/dns.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip4.h"
#include "lwip/raw.h"
#include "lwip/tcp.h"
#include "pico/stdlib.h"
#include "wifi.h"
#include "wpa.h"

// ---- ping --------------------------------------------------------------------------------------

enum { PING_ID = 0x4359 };
static struct raw_pcb *ping;
static int ping_left, ping_sent, ping_good, ping_bytes;
static uint32_t ping_at, ping_us;
static bool ping_waits;

static uint8_t pattern(int i) {
    return i & 1 ? i >> 8 : i;
}

static u8_t ping_answer(void *arg, struct raw_pcb *pcb, struct pbuf *b, const ip_addr_t *from) {
    struct icmp_echo_hdr h;
    int at = IPH_HL_BYTES((struct ip_hdr *)b->payload);
    if (pbuf_copy_partial(b, &h, sizeof h, at) != sizeof h || h.type != ICMP_ER || h.id != PING_ID)
        return 0;
    at += sizeof h;
    bool ok = ping_waits && h.seqno == lwip_htons(ping_sent) && b->tot_len == at + ping_bytes;
    for (int i = 0; ok && i < ping_bytes; i++)
        ok = pbuf_get_at(b, at + i) == pattern(i);
    if (ok)
        ping_good++, ping_us += time_us_32() - ping_at, ping_waits = false;
    pbuf_free(b);
    return 1;
}

static void ping_start(int count, int bytes) {
    if (!ping)
        ping = raw_new(IP_PROTO_ICMP), raw_recv(ping, ping_answer, NULL);
    ping_left = count, ping_bytes = bytes > 1472 ? 1472 : bytes;
    ping_sent = ping_good = ping_us = 0, ping_waits = false;
}

static void ping_poll(void) {  // the next one after an answer, or after 1 s
    if (ping_waits && time_us_32() - ping_at < 1000000)
        return;
    if (!ping_left) {
        if (ping_sent)
            printf("%d of %d pings came back, %lu us\n", ping_good, ping_sent,
                   ping_good ? ping_us / ping_good : 0);
        ping_sent = 0, ping_waits = false;
        return;
    }
    struct pbuf *b = pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr) + ping_bytes, PBUF_RAM);
    if (!b)
        return;
    struct icmp_echo_hdr *h = b->payload;
    ICMPH_TYPE_SET(h, ICMP_ECHO), ICMPH_CODE_SET(h, 0);
    h->id = PING_ID, h->seqno = lwip_htons(++ping_sent), h->chksum = 0;
    for (int i = 0; i < ping_bytes; i++)
        ((uint8_t *)(h + 1))[i] = pattern(i);
    h->chksum = inet_chksum(h, b->len);
    ping_left--, ping_waits = true, ping_at = time_us_32();
    raw_sendto(ping, b, netif_ip_gw4(&wifi_if));
    pbuf_free(b);
}

// ---- a page ------------------------------------------------------------------------------------

static struct tcp_pcb *page;
static char host[64], path[128], status[64];  // the first line of the answer
static uint32_t page_at, page_bytes, page_crc, status_n, line_ends;

static void page_done(const char *how) {
    uint32_t ms = (time_us_32() - page_at) / 1000;
    printf("%s: \"%s\", %lu bytes in %lu ms, CRC-32 %08lx\n", how, status, page_bytes, ms, ~page_crc);
    page = NULL;
}

static void page_byte(uint8_t c) {
    if (line_ends < 4) {  // an empty line ends the header
        line_ends = c == "\r\n\r\n"[line_ends] ? line_ends + 1 : c == '\r';
        if (c == '\r')
            status_n = sizeof status;
        if (status_n < sizeof status - 1)
            status[status_n++] = c, status[status_n] = 0;
        return;
    }
    static const uint32_t half[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    page_bytes++, page_crc ^= c;
    for (int i = 0; i < 2; i++)
        page_crc = page_crc >> 4 ^ half[page_crc & 15];
}

static err_t page_come(void *arg, struct tcp_pcb *t, struct pbuf *b, err_t e) {
    if (!b) {
        tcp_recv(t, NULL), tcp_err(t, NULL);
        page_done("got it");
        return tcp_close(t);
    }
    for (struct pbuf *q = b; q; q = q->next)
        for (int i = 0; i < q->len; i++)
            page_byte(((uint8_t *)q->payload)[i]);
    tcp_recved(t, b->tot_len);
    pbuf_free(b);
    return ERR_OK;
}

static void page_broken(void *arg, err_t e) {
    page_done("broken off");
}

static err_t page_ask(void *arg, struct tcp_pcb *t, err_t e) {
    static char s[256];
    int n = snprintf(s, sizeof s, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
    return tcp_write(t, s, n, TCP_WRITE_FLAG_COPY);
}

static void page_found(const char *name, const ip_addr_t *a, void *arg) {
    if (!page)
        return;
    if (a && !tcp_connect(page, a, 80, page_ask))
        return;
    printf("no address for %s\n", host);
    tcp_abort(page);
}

static void page_get(void) {
    ip_addr_t a;
    if (page)
        tcp_abort(page);
    page_bytes = status_n = line_ends = 0, page_crc = ~0u, status[0] = 0, page_at = time_us_32();
    page = tcp_new();
    tcp_recv(page, page_come), tcp_err(page, page_broken);
    err_t e = dns_gethostbyname(host, &a, page_found, NULL);
    if (e != ERR_INPROGRESS)
        page_found(host, e ? NULL : &a, NULL);
}

// ---- commands ----------------------------------------------------------------------------------

static void show(void) {
    wmac_count_t c;
    cyw_check(wmac_read_count(&c));
    printf("%s, channel %d, %d dBm\n", wifi_up() ? ip4addr_ntoa(netif_ip4_addr(&wifi_if)) : "not in a network",
           wifi_channel, wifi_dbm);
    printf("frames heard: %lu good, %lu broken, %lu did not come; acknowledged %lu, %lu came again; "
           "sent %lu; wrong proof %lu, old number %lu\n",
           c.good, c.bad, c.missing, c.acknowledged, c.again, c.sent, wpa_wrong, wpa_old);
}

static void command(char *in) {
    static char name[33];
    char *rest = in[0] && in[1] == ' ' ? in + 2 : "";
    int count = 10, bytes = 32;
    switch (in[0]) {
    case 'n':
        if (!rest[0] || strlen(rest) > 32)
            break;
        strcpy(name, rest);
        printf("name set, now w and the password\n");
        return;
    case 'w':
        if (!name[0] || strlen(rest) < 8 || strlen(rest) > 63)
            break;
        printf("searching\n");
        wifi_join(name, rest);
        return;
    case 'p':
        sscanf(rest, "%d %d", &count, &bytes);
        if (!wifi_up() || count < 1 || bytes < 0)
            break;
        ping_start(count, bytes);
        return;
    case 'g':
        strcpy(path, "/");
        if (!wifi_up() || sscanf(rest, "%63s %127s", host, path) < 1)
            break;
        page_get();
        return;
    case 's':
        show();
        return;
    case 'l':
        wifi_leave();
        printf("left\n");
        return;
    }
    printf("not understood, or not now\n");
}

static void address(struct netif *n) {
    if (!ip4_addr_isany(netif_ip4_addr(n)))
        printf("my address is %s\n", ip4addr_ntoa(netif_ip4_addr(n)));
}

int main(void) {
    static char line[200];
    stdio_init_all();
    wifi_begin();
    netif_set_status_callback(&wifi_if, address);
    for (uint32_t n = 0;;) {
        wifi_poll();
        ping_poll();
        int c = getchar_timeout_us(0);
        if (c >= ' ' && n < sizeof line - 1)
            line[n++] = c;
        if (n && (c == '\r' || c == '\n')) {
            command(line);
            memset(line, 0, sizeof line);
            n = 0;
        }
    }
}
