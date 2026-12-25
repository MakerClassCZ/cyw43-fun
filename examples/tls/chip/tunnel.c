// TLS tunnels inside the Wi-Fi chip, next to its firmware: the Pico gives a host name and exchanges
// plain text with it through shared memory, the chip does DNS, TCP, TLS 1.2 and the check of the
// certificate.
#include "cyw_chip.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "bearssl.h"
#include "ec.h"
#include "rsa.h"
#include "../protocol.h"

CYW_SHARED(shared_t, shared) = {.version = TUNNEL_VERSION};
#define status  shared.status
#define control shared.control
#define opens   shared.open
#define health  shared.health

typedef struct {
    struct tcp_pcb *pcb;
    ip_addr_t addr;
    volatile int dns;  // 0 waits, 1 found, -1 not found
    uint32_t t0, closing;
    bool connected, eof, old, goodbye;
    struct pbuf *rxq;  // received, not yet taken by TLS
    uint32_t rxo;
    br_ssl_client_context cc;
    uint8_t in[BR_SSL_BUFSIZE_INPUT], out[TX_BYTES + 85];
} conn_t;

static conn_t conns[CONNS];
static int shaking = -1;  // one handshake at a time, they share the certificate checker

static uint32_t rnd = 1;

void chip_assert(int line) {
    if (!health.lwip_assert)
        health.lwip_assert = line;
}

uint32_t chip_rand(void) {
    rnd = (rnd ^ cyw_cycles()) * 1664525u + 1013904223u;
    return rnd ^ rnd >> 15;
}

sys_prot_t sys_arch_protect(void) {
    return cyw_lock();
}

void sys_arch_unprotect(sys_prot_t was) {
    cyw_unlock(was);
}

static volatile uint32_t now;

static void tick(void) {
    now++;
}

u32_t sys_now(void) {
    return now;
}

static uint8_t secret[32];

uint32_t chip_isn(uint32_t from, uint32_t from_port, uint32_t to, uint32_t to_port) {  // RFC 6528
    uint32_t x[8] = {from, from_port, to, to_port};
    br_sha256_context h;
    br_sha256_init(&h);
    br_sha256_update(&h, x, 16);
    br_sha256_update(&h, secret, sizeof secret);
    br_sha256_out(&h, x);
    return x[0] + now * 250;
}

// ---- Packets
static struct netif nif;
#define RING PBUF_POOL_SIZE
static struct pbuf *ring[RING];
static volatile uint32_t rh, rt;

bool cyw_wifi_on_packet(const uint8_t *e, uint32_t n) {
    bool ours = false, copy = false;
    if (!nif.input || n < 42 || e[0] & 1 || e[12] != 8)
        return false;
    if (e[13] == 6)
        copy = e[21] == 2;  // ARP answers go to both sides
    else if (!e[13] && e[14] >> 4 == 4 && (e[23] == 6 || e[23] == 17) && !(e[20] & 0x3f) &&
             !e[21]) {
        const uint8_t *u = e + 14 + (e[14] & 15) * 4;
        uint32_t port = u[2] << 8 | u[3];
        ours = copy = u + 4 <= e + n && port >= 40000 && port <= 40999;
    }
    if (copy) {
        struct pbuf *p =
            rh - rt < RING && n <= PBUF_POOL_BUFSIZE ? pbuf_alloc(PBUF_RAW, n, PBUF_POOL) : NULL;
        if (p) {
            memcpy(p->payload, e, n);
            ring[rh % RING] = p;
            rh++;
        } else
            health.lost++;
    }
    return ours;
}

static err_t link_out(struct netif *nif, struct pbuf *p) {
    if (p->next)  // does not happen with LWIP_NETIF_TX_SINGLE_PBUF
        return ERR_BUF;
    return cyw_wifi_send_packet(p->payload, p->tot_len) ? ERR_OK : ERR_MEM;
}

static err_t nif_init(struct netif *n) {
    n->name[0] = 'c';
    n->name[1] = 'h';
    n->mtu = 1500;
    n->hwaddr_len = 6;
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_LINK_UP;
    n->output = etharp_output;
    n->linkoutput = link_out;
    return ERR_OK;
}

static void network(const open_t *o) {
    ip4_addr_t ip = {o->ip}, mask = {o->mask}, gw = {o->gw};
    ip_addr_t dns = {o->dns};
    if (!nif.input) {
        br_sha256_context h;
        br_sha256_init(&h);
        br_sha256_update(&h, o->seed, sizeof o->seed);
        br_sha256_out(&h, secret);
        memcpy(&rnd, secret + 28,
               4);  // other ports than before a restart, the servers still remember those
        lwip_init();
        memcpy(nif.hwaddr, o->mac, 6);
        netif_add(&nif, &ip, &mask, &gw, NULL, nif_init, ethernet_input);
        netif_set_default(&nif);
        netif_set_up(&nif);
    } else if (nif.ip_addr.addr != ip.addr || nif.netmask.addr != mask.addr ||
               nif.gw.addr != gw.addr)
        netif_set_addr(&nif, &ip, &mask, &gw);
    dns_setserver(0, &dns);
}

static void pump(void) {
    if (!nif.input)
        return;
    while (rh != rt) {
        struct pbuf *p = ring[rt % RING];
        rt++;
        if (nif.input(p, &nif) != ERR_OK)
            pbuf_free(p);
    }
    sys_check_timeouts();
}

// ---- One connection
static conn_t *of(int i) {
    return &conns[i];
}

static void end(int i, int err) {
    if (status[i].state != T_ENDED) {
        status[i].err = err;
        status[i].state = T_ENDED;
    }
    if (shaking == i)
        shaking = -1;
}

static err_t on_recv(void *a, struct tcp_pcb *p, struct pbuf *b, err_t e) {
    conn_t *c = a;
    if (!b)
        c->eof = true;
    else if (c->rxq && pbuf_clen(c->rxq) >= 7)
        return ERR_MEM;  // lwIP gives it again later. Keeps many small packets from taking the
                         // whole pool
    else if (c->rxq)
        pbuf_cat(c->rxq, b);
    else
        c->rxq = b;
    return ERR_OK;
}

static void on_err(void *a, err_t e) {
    conn_t *c = a;
    c->pcb = NULL;
    end(c - conns, e);
}

static err_t on_connect(void *a, struct tcp_pcb *p, err_t e) {
    ((conn_t *)a)->connected = true;
    return ERR_OK;
}

static void on_dns(const char *n, const ip_addr_t *found, void *a) {
    conn_t *c = a;
    if (found)
        c->addr = *found;
    c->dns = found ? 1 : -1;
}

static void hang_up(conn_t *c, bool abort) {
    if (c->rxq)
        pbuf_free(c->rxq);
    c->rxq = NULL;
    struct tcp_pcb *p = c->pcb;
    c->pcb = NULL;
    if (!p)
        return;
    tcp_arg(p, NULL);
    tcp_recv(p, NULL);
    tcp_err(p, NULL);
    tcp_setprio(p, TCP_PRIO_MIN);  // makes room for a new one if the server does not end its side
    if (abort || tcp_close(p) != ERR_OK)
        tcp_abort(p);
}

#include "tls.h"

static void take_text(int i) {  // from the Pico to TLS
    conn_t *c = of(i);
    size_t l;
    uint32_t seq = control[i].tx_seq, n = control[i].tx_len;
    unsigned char *b = seq != status[i].tx_ack ? br_ssl_engine_sendapp_buf(&c->cc.eng, &l) : NULL;
    if (!b || n > TX_BYTES || l < n)
        return;
    memcpy(b, shared.tx[i], n);
    br_ssl_engine_sendapp_ack(&c->cc.eng, n);
    br_ssl_engine_flush(&c->cc.eng, 0);
    status[i].tx_ack = seq;
}

static void tls_step(int i) {
    conn_t *c = of(i);
    br_ssl_engine_context *g = &c->cc.eng;
    for (bool moved = true; moved && status[i].state != T_ENDED;) {
        moved = false;
        uint32_t s = br_ssl_engine_current_state(g);
        size_t l;
        unsigned char *b;
        if (s & BR_SSL_SENDREC)
            moved |= tls_out(c);
        if (s & BR_SSL_CLOSED) {
            int e = br_ssl_engine_last_error(g);
            status[i].tls_err = e;
            end(i, e ? E_TLS : E_OK);
            return;
        }
        if (status[i].state == T_HANDSHAKE && s & BR_SSL_SENDAPP) {
            status[i].ms_tls = now - c->t0;
            tls_ready(i);
            shaking = -1;
            status[i].state = T_READY;
        }
        if (status[i].state == T_READY)
            take_text(i);
        if (status[i].rx_len && control[i].rx_ack == status[i].rx_seq) {
            uint32_t n = status[i].rx_len;
            status[i].rx_len = 0;
            br_ssl_engine_recvapp_ack(g, n);
            moved = true;
        }
        s = br_ssl_engine_current_state(g);
        if (!status[i].rx_len && s & BR_SSL_RECVAPP && (b = br_ssl_engine_recvapp_buf(g, &l))) {
            status[i].rx_at = (uint32_t)b;
            status[i].rx_len = l;
            __asm volatile("dmb");
            status[i].rx_seq++;
        }
        if (s & BR_SSL_RECVREC && c->rxq && (b = br_ssl_engine_recvrec_buf(g, &l))) {
            uint32_t k = LWIP_MIN(c->rxq->len - c->rxo, l);
            memcpy(b, (uint8_t *)c->rxq->payload + c->rxo, k);
            c->rxo += k;
            if (c->rxo == c->rxq->len) {
                struct pbuf *q = c->rxq;
                c->rxq = q->next;
                if (c->rxq)
                    pbuf_ref(c->rxq);
                pbuf_free(q);
                c->rxo = 0;
            }
            if (c->pcb)
                tcp_recved(c->pcb, k);
            br_ssl_engine_recvrec_ack(g, k);
            moved = true;
        }
    }
    if (c->pcb && c->pcb->flags & TF_ACK_DELAY &&
        rh == rt) {  // many servers wait for it before they send the rest
        tcp_ack_now(c->pcb);
        tcp_output(c->pcb);
    }
    if (c->eof && !c->rxq && !status[i].rx_len && status[i].state != T_ENDED)
        end(i, E_CUT);
}

static void free_it(int i) {  // nothing of it stays for the next one
    status[i].rx_len = status[i].rx_at = 0;
    memset(of(i), 0, sizeof conns[i]);
    memset(&opens[i], 0, sizeof opens[i]);
    memset(shared.tx[i], 0, TX_BYTES);
    status[i].state = T_FREE;
}

static void begin(int i) {
    conn_t *c = of(i);
    memset(c, 0, sizeof *c);
    status[i].err = status[i].tls_err = status[i].rx_len = 0;
    status[i].resumed = status[i].suite = status[i].ms_dns = status[i].ms_connect =
        status[i].ms_tls = 0;
    status[i].ask_seq = control[i].key_seq;
    status[i].rx_seq = control[i].rx_ack;
    status[i].tx_ack = control[i].tx_seq;
    c->t0 = now;
    network(&opens[i]);
    rnd ^= opens[i].seed[0] | opens[i].seed[1] << 8 | opens[i].seed[2] << 16;
    status[i].state = T_DNS;
    err_t e = dns_gethostbyname(opens[i].host, &c->addr, on_dns, c);
    if (e != ERR_INPROGRESS)
        c->dns = e == ERR_OK ? 1 : -1;
}

static void step(int i) {
    conn_t *c = of(i);
    uint32_t want = control[i].want;
    if (status[i].state == T_FREE) {
        if (want == T_OPEN)
            begin(i);
        return;
    }
    if (want == T_CLOSE && status[i].state != T_CLOSING) {
        bool nice = status[i].state == T_READY;
        if (nice) {
            c->closing = now;
            status[i].state = T_CLOSING;
        } else {
            hang_up(c, status[i].err != E_OK || status[i].state != T_ENDED);
            if (shaking == i)
                shaking = -1;
            free_it(i);
            return;
        }
    }
    int e;
    switch (status[i].state) {
    case T_DNS:
        if (!c->dns)
            break;
        status[i].ms_dns = now - c->t0;
        if (c->dns < 0)
            return end(i, E_DNS);
        if (!(c->pcb = tcp_new()))
            return end(i, E_MEM);
        tcp_arg(c->pcb, c);
        tcp_recv(c->pcb, on_recv);
        tcp_err(c->pcb, on_err);
        tcp_nagle_disable(c->pcb);
        status[i].state = T_CONNECT;
        if ((e = tcp_connect(c->pcb, &c->addr, opens[i].port, on_connect)) != ERR_OK)
            return end(i, e);
        break;
    case T_CONNECT:
        if (!c->connected)
            break;
        status[i].ms_connect = now - c->t0;
        status[i].state = T_WAIT;
        // fall through
    case T_WAIT:
        if (shaking >= 0)
            break;
        shaking = i;
        status[i].state = T_HANDSHAKE;
        if ((e = tls_start(i)))
            return end(i, e);
        // fall through
    case T_HANDSHAKE:
    case T_READY:
        tls_step(i);
        break;
    case T_CLOSING: {
        take_text(i);
        while (tls_out(c)) {
        }
        bool sent = !(br_ssl_engine_current_state(&c->cc.eng) & BR_SSL_SENDREC);
        if (sent && !c->goodbye && control[i].tx_seq == status[i].tx_ack) {
            c->goodbye = true;
            br_ssl_engine_close(&c->cc.eng);
            while (tls_out(c)) {
            }
            sent = !(br_ssl_engine_current_state(&c->cc.eng) & BR_SSL_SENDREC);
        }
        bool late = now - c->closing > 5000;
        if ((sent && c->goodbye) || late || !c->pcb) {
            hang_up(c, late);
            free_it(i);
        }
    }
    }
}

void cyw_setup(void) {
    cyw_timer(1000, tick);
}

void cyw_loop(void) {
    uint32_t before = now;
    pump();
    for (int i = 0; i < CONNS; i++)
        step(i);
    health.loops++;
    if (before % 256 == 0)
        health.stack_left = cyw_stack_left();
    cyw_sleep_until(rh != rt || now != before);
}
