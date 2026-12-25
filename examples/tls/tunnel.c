#include <string.h>
#include "pico/cyw43_arch.h"
#include "lwip/dns.h"
#include "../oscillator.h"
#include "tunnel.h"

static struct {
    bool open;
    control_t control;
    uint32_t done;  // of the text at status.rx_at
} t[CONNS];

static const cyw_program_t *program;
static uint32_t at;  // where shared_t is in the chip
#define AT(f) (at + offsetof(shared_t, f))

int tunnel_begin(const cyw_program_t *p, uint32_t offset) {
    memset(t, 0, sizeof t);
    program = p;
    int e = cyw_run(p);
    at = cyw_wifi_base + offset;
    if (!e && cyw_r32(AT(version)) != TUNNEL_VERSION)
        e = CYW_E_MODE;
    return e;
}

bool tunnel_alive(void) {
    return program && cyw_wifi_base && cyw_box(program).state == CYW_ALIVE &&
           cyw_r32(AT(version)) == TUNNEL_VERSION;
}

static int put_control(int i) {
    cyw_write(AT(control[i]), &t[i].control, sizeof t[i].control);
    return cyw_bus_error();
}

int tunnel_status(int i, status_t *s) {
    cyw_read(AT(status[i]), s, sizeof *s);
    if (cyw_bus_error())
        return -1;
    if (t[i].open && s->state == T_HANDSHAKE && s->ask_seq != t[i].control.key_seq) {
        const uint8_t *key;
        uint32_t n = tunnel_root(i, s->ask, s->ask_index, &key);
        if (n > KEY_BYTES)
            n = 0;
        if (n)
            cyw_write(AT(key), key, n);
        t[i].control.key_len = n;
        t[i].control.key_seq = s->ask_seq;
        return put_control(i);
    }
    return 0;
}

int tunnel_open(const tunnel_options_t *q) {
    open_t o;
    status_t s;
    int i = 0;
    for (; i < CONNS; i++)
        if (!t[i].open && !tunnel_status(i, &s) && s.state == T_FREE)
            break;
    if (i == CONNS || strlen(q->host) >= sizeof o.host ||
        (q->sni && strlen(q->sni) >= sizeof o.sni))
        return -1;
    struct netif *nif = &cyw43_state.netif[CYW43_ITF_STA];
    memset(&o, 0, sizeof o);
    o.ip = nif->ip_addr.addr;
    o.mask = nif->netmask.addr;
    o.gw = nif->gw.addr;
    o.dns = dns_getserver(0)->addr;
    memcpy(o.mac, nif->hwaddr, 6);
    o.port = q->port;
    o.days = q->time ? q->time / 86400 + 719528 : 0;
    o.secs = q->time % 86400;
    o.trust = q->trust;
    o.resume = q->resume;
    uint32_t bits[SEED_BYTES / 4];  // all keys come from it, the chip mixes it with HMAC-SHA-256
    cyw43_arch_lwip_begin();        // lwIP may use the same generator, in an interrupt
    bool good = oscillator(bits, SEED_BYTES * 8);
    cyw43_arch_lwip_end();
    if (!good)
        return -1;
    memcpy(o.seed, bits, sizeof bits);
    memset(bits, 0, sizeof bits);
    strcpy(o.host, q->host);
    strcpy(o.sni, q->sni ? q->sni : "");
    cyw_write(AT(open[i]), &o, sizeof o);
    memset(o.seed, 0, sizeof o.seed);
    t[i].control.want = T_OPEN;
    t[i].done = 0;
    if (put_control(i))
        return -1;
    t[i].open = true;
    return i;
}

int tunnel_write(int i, const void *from, uint32_t bytes) {
    status_t s;
    if (tunnel_status(i, &s) || s.state == T_ENDED)
        return -1;
    if (s.state != T_READY || s.tx_ack != t[i].control.tx_seq || !bytes)
        return 0;
    bytes = MIN(bytes, TX_BYTES);
    cyw_write(AT(tx[i]), from, bytes);
    t[i].control.tx_len = bytes;
    t[i].control.tx_seq++;
    return put_control(i) ? -1 : (int)bytes;
}

int tunnel_read(int i, void *to, uint32_t bytes) {
    status_t s;
    if (tunnel_status(i, &s))
        return -1;
    if (s.state == T_FREE)  // the chip has not begun yet
        return 0;
    if (!s.rx_len || s.rx_seq == t[i].control.rx_ack)
        return s.state == T_ENDED ? -1 : 0;
    bytes = MIN(bytes, s.rx_len - t[i].done);
    cyw_read(s.rx_at + t[i].done, to, bytes);
    t[i].done += bytes;
    if (t[i].done == s.rx_len) {
        t[i].done = 0;
        t[i].control.rx_ack = s.rx_seq;
        put_control(i);
    }
    return bytes;
}

void tunnel_close(int i) {
    t[i].control.want = T_CLOSE;
    put_control(i);
    t[i].open = false;
}

int tunnel_ready(int i) {
    status_t s;
    if (tunnel_status(i, &s) || s.state == T_ENDED)
        return TUNNEL_CAN_READ | TUNNEL_CAN_WRITE;
    return (s.rx_len && s.rx_seq != t[i].control.rx_ack ? TUNNEL_CAN_READ : 0) |
           (s.state == T_READY && s.tx_ack == t[i].control.tx_seq ? TUNNEL_CAN_WRITE : 0);
}

int tunnel_health(health_t *h) {
    cyw_read(AT(health), h, sizeof *h);
    return cyw_bus_error();
}
