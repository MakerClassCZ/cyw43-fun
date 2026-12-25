// A Matter light on Thread: the LED of the board, switched from Home Assistant or another controller.
// matter-c is the protocol, OpenThread the network and the Wi-Fi chip its radio. The rest of the
// program is ../thread/main.c, which calls app_poll() here. What matter-c wants from the outside is
// in this file: UDP, the registration of its services at the border router (SRP), time and random
// numbers. The network itself is in network.c.
//
// To join the Thread network, on USB as in ../thread:
//            dataset set active HEX
//            ifconfig up
//            thread start
// Then add the light in the controller with the code 2333-171-2339 (PIN 20202021). The board can
// be added in the first 15 minutes after its start; restart it to open that time again.
// "factoryreset" forgets everything.
//
// Every board has the same code and the same public development key: for experiments only.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "crypto/matter_crypto_mbedtls.h"
#include "cyw/host.h"
#include "cyw/regs.h"
#include "hardware/watchdog.h"
#include "matter_discovery.h"
#include "identity.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "place.h"
#include "rgb_light.h"
#include "runtime/matter_host_limits.h"
#include "runtime/matter_runtime.h"
#include "network.h"
#include <openthread/dataset.h>
#include <openthread/ip6.h>
#include <openthread/link.h>
#include <openthread/message.h>
#include <openthread/srp_client.h>
#include <openthread/thread.h>
#include <openthread/udp.h>
#include <openthread/platform/entropy.h>

enum { PORT = 5540, PIN = 20202021, DISCRIMINATOR = 2651, IFACE = 1, WAITING = 4 };

static otInstance *net;
static Matter_Runtime_T runtime;
static Matter_Udp_T udp;
static Matter_Lab_Rgb_T light;
static uint8_t mac[6];
static bool failed;

static uint64_t now(void) { return time_us_64() / 1000; }

#define NEED(x)                                                                                    \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            printf("matter: line %d failed: %s\n", __LINE__, #x);                                  \
            failed = true;                                                                         \
            return;                                                                                \
        }                                                                                          \
    } while (0)

// ---- UDP ---------------------------------------------------------------------------------------

typedef struct packet {
    struct packet *next;
    Matter_Udp_Datagram_T d;
    uint8_t bytes[];
} packet_t;

static otUdpSocket sock;
static packet_t *first, **last = &first;
static uint32_t waiting;
static Matter_Operation_Id_T epoch;
static uint64_t sent;  // the request to report as done

static void udp_in(void *user, otMessage *m, const otMessageInfo *info) {
    uint16_t at = otMessageGetOffset(m), n = otMessageGetLength(m) - at;
    if (!epoch || !n || n > MATTER_UDP_MAX_PAYLOAD || waiting == WAITING)
        return;  // lost: the sender repeats it
    packet_t *p = calloc(1, sizeof *p + n);
    if (!p)
        return;
    otMessageRead(m, at, p->bytes, n);
    p->d.data = p->bytes;
    p->d.size = n;
    memcpy(p->d.path.local.address, &info->mSockAddr, 16);
    memcpy(p->d.path.peer.address, &info->mPeerAddr, 16);
    p->d.path.local.port = info->mSockPort;
    p->d.path.peer.port = info->mPeerPort;
    p->d.path.interface_id = IFACE;
    *last = p;
    last = &p->next;
    waiting++;
}

static Matter_Result_T udp_open(void *user, Matter_Operation_Id_T e) {
    otSockAddr here = {.mPort = PORT};
    if (otUdpOpen(net, &sock, udp_in, NULL))
        return MATTER_PORT_ERROR;
    if (otUdpBind(net, &sock, &here, OT_NETIF_THREAD_INTERNAL)) {
        otUdpClose(net, &sock);
        return MATTER_PORT_ERROR;
    }
    epoch = e;
    return MATTER_OK;
}

static void udp_close(void *user, Matter_Operation_Id_T e) {
    epoch = 0;
    otUdpClose(net, &sock);
    while (first) {
        packet_t *p = first;
        first = p->next;
        free(p);
    }
    last = &first;
    waiting = 0;
}

static Matter_Result_T udp_out(void *user, uint64_t request, const Matter_Udp_Datagram_T *d) {
    otMessageInfo to = {.mPeerPort = d->path.peer.port, .mSockPort = PORT};
    memcpy(&to.mPeerAddr, d->path.peer.address, 16);
    memcpy(&to.mSockAddr, d->path.local.address, 16);
    otMessage *m = otUdpNewMessage(net, NULL);
    if (!m)
        return MATTER_WOULD_BLOCK;
    otError e = otMessageAppend(m, d->data, d->size);
    if (!e)
        e = otUdpSend(net, &sock, m, &to);
    if (e) {
        otMessageFree(m);
        if (e == OT_ERROR_NO_BUFS)
            return MATTER_WOULD_BLOCK;
        printf("matter: send: %s\n", otThreadErrorToString(e));
        return MATTER_OFFLINE;
    }
    sent = request;
    return MATTER_OK;
}

static void udp_cancel(void *user, uint64_t request) {}
static void udp_gone(void *user) {}

static void udp_poll(void) {
    if (sent) {
        uint64_t r = sent;
        sent = 0;
        if (matter_udp_complete(udp, r, MATTER_OPERATION_SUCCEEDED) == MATTER_BUSY)
            sent = r;
    }
    if (first) {
        packet_t *p = first;
        first = p->next;
        if (!first)
            last = &first;
        waiting--;
        matter_udp_receive(udp, epoch, &p->d, false);
        free(p);
    }
    matter_udp_process(udp);
}

static void received(void *user, const Matter_Udp_Datagram_T *d) { matter_runtime_received(runtime, d); }
static void was_sent(void *user, uint64_t id, Matter_Operation_Result_T r) {
    matter_runtime_sent(runtime, id, r);
}

// ---- services, registered at the border router --------------------------------------------------

typedef struct {
    Matter_Discovery_T record;
    otSrpClientService s;
    const char *subtypes[5];
    otDnsTxtEntry txt[3];
    char name[20];
    bool leaving;
} service_t;
static service_t services[1 + MATTER_FABRIC_CAPACITY];  // to be added, and one for each fabric
static uint8_t mode, chance8[8];

static void service_add(service_t *v, Matter_Discovery_T record) {
    if (!record)
        return;
    const Matter_Mdns_Record_T *r = matter_discovery_record(record);
    memset(v, 0, sizeof *v);
    v->record = record;
    snprintf(v->name, sizeof v->name, "%s.%s", r->service, r->protocol);
    for (int i = 0; i < r->subtype_count; i++)
        v->subtypes[i] = r->subtypes[i];
    for (int i = 0; i < r->txt_count; i++)
        v->txt[i] = (otDnsTxtEntry){r->txt[i].key, (const uint8_t *)r->txt[i].value, strlen(r->txt[i].value)};
    v->s = (otSrpClientService){.mName = v->name, .mInstanceName = r->instance, .mSubTypeLabels = v->subtypes,
                                .mTxtEntries = v->txt, .mNumTxtEntries = r->txt_count, .mPort = r->port};
    otError e = otSrpClientAddService(net, &v->s);
    printf("matter: announce %s %s: %s\n", v->name, r->instance, otThreadErrorToString(e));
}

static void service_remove(service_t *v) {
    if (v->record && !v->leaving) {
        v->leaving = true;
        otSrpClientRemoveService(net, &v->s);
    }
}

static void srp_news(otError e, const otSrpClientHostInfo *host, const otSrpClientService *have,
                     const otSrpClientService *gone, void *user) {
    if (e)
        printf("matter: registration: %s\n", otThreadErrorToString(e));
    for (; gone; gone = gone->mNext)
        for (int i = 0; i < 1 + MATTER_FABRIC_CAPACITY; i++)
            if (gone == &services[i].s) {
                matter_discovery_delete(services[i].record);
                services[i].record = NULL;
            }
}

static void services_poll(void) {
    uint16_t which = DISCRIMINATOR;
    uint8_t m = matter_runtime_commissioning_mode(runtime, &which);
    if (m != mode)
        service_remove(&services[0]);
    if (m && !services[0].record) {
        // Always the same name: the border router keeps a name for two hours, and with a new one after
        // each start the controllers would find boards that are gone
        memcpy(chance8, otLinkGetExtendedAddress(net), 8);
        chance8[0] ^= 0x55;
        service_add(&services[0], matter_discovery_commissionable(mac, chance8, which, m, PORT));
        mode = m;
    }
    const Matter_Fabric_View_T *f = matter_runtime_fabrics(runtime);
    for (int i = 0; f && i < MATTER_FABRIC_CAPACITY; i++) {
        service_t *v = &services[1 + i];
        const Matter_Fabric_Record_T *r = &f->records[i];
        if (v->record && (!r->index || strcmp(matter_discovery_record(v->record)->instance, r->discovery_instance)))
            service_remove(v);
        if (r->index && !v->record)
            service_add(v, matter_discovery_operational(mac, r->compressed_id, r->node_id, PORT));
    }
}

// ---- the rest that matter-c asks for -------------------------------------------------------------

// The board has no clock: the time when this was built, and what has passed since the start
static time_t clock_now(void) { return BUILT + now() / 1000; }

static Matter_Result_T utc(void *user, Matter_Cert_Time_T *to) {
    time_t t = clock_now();
    struct tm v;
    gmtime_r(&t, &v);
    *to = (Matter_Cert_Time_T){v.tm_year + 1900, v.tm_mon + 1, v.tm_mday, v.tm_hour, v.tm_min, v.tm_sec};
    return MATTER_OK;
}

static Matter_Result_T timestamp(void *user, uint32_t *to) {
    *to = clock_now() - 946684800;  // since 2000
    return MATTER_OK;
}

static Matter_Result_T entropy(void *user, uint8_t *to, size_t n) {
    otPlatEntropyGet(to, n);
    return MATTER_OK;
}

static Matter_Result_T regulatory(void *user, const Matter_Root_Settings_T *s, uint8_t candidate, bool *ok) {
    *ok = true;  // the channel and the power belong to Thread
    return MATTER_OK;
}

static void log_line(void *user, const char *text) {
    if (strncmp(text, "COMMISSION_REQUEST", 18))
        printf("mc: %s", text);
}

static Matter_Result_T event_load(void *user, uint64_t *high) {
    return matter_store_host_event_load(matter_runtime_store(runtime), high);
}
static Matter_Result_T event_store(void *user, uint64_t high) {
    return matter_store_host_event_store(matter_runtime_store(runtime), high);
}

static void led(bool lit) {  // it hangs on pin 0 of the Wi-Fi chip
    cyw_w32(CC_PIN_GROUP, 0);
    cyw_w32(CC_PIN_FUNCTION, (cyw_r32(CC_PIN_FUNCTION) & ~0xfu) | 1);  // connect it to the GPIO registers
    cyw_w32(CC_GPIO_CONTROL, cyw_r32(CC_GPIO_CONTROL) & ~1u);
    cyw_w32(CC_GPIO_OUT, (cyw_r32(CC_GPIO_OUT) & ~1u) | lit);
    cyw_w32(CC_GPIO_OE, cyw_r32(CC_GPIO_OE) | 1);
}

// OpenThread and Mbed TLS take their memory from the heap of the Pico, as matter-c does
void *otPlatCAlloc(size_t n, size_t size) { return calloc(n, size); }
void otPlatFree(void *p) { free(p); }

// ---- start and loop ------------------------------------------------------------------------------

#define TEXT(to, s) ((to).size = strlen(s), memcpy((to).data, s, strlen(s)))

static void start(otInstance *ot) {
    static Matter_Root_Config_T id;
    static Matter_Runtime_Config_T c;
    net = ot;
    uint64_t t = now();

    pico_unique_board_id_t u;
    pico_get_unique_board_id(&u);
    memcpy(mac, u.id + 2, 6);
    mac[0] = (mac[0] & 0xfe) | 2;

    Matter_Crypto_Entropy_Port_T ep = {NULL, entropy};
    Matter_Crypto_Mbedtls_T crypto = matter_crypto_mbedtls_new(&ep);
    NEED(crypto);
    NEED(matter_crypto_mbedtls_port(crypto, &c.crypto) == MATTER_OK);
    NEED(matter_crypto_mbedtls_credentials(crypto, &c.credentials) == MATTER_OK);

    char unique[13];
    for (int i = 0; i < 6; i++)
        snprintf(unique + 2 * i, 3, "%02X", mac[i]);
    TEXT(id.vendor_name, "cyw43-fun");
    TEXT(id.product_name, "Pico light");
    TEXT(id.hardware_string, PICO_BOARD);
    TEXT(id.software_string, "test");
    TEXT(id.unique_id, unique);
    id.vendor_id = 0xfff1;
    id.product_id = 0x8000;
    id.software_version = id.hardware_version = id.configuration_version = 1;
    id.basic_version = id.descriptor_version = 1;
    id.settings.location[0] = id.settings.location[1] = 'X';
    id.capabilities = (Matter_Root_Capabilities_T)MATTER_HOST_CAPABILITIES;

    c.identity = &id;
    c.utc = utc;
    c.timestamp = timestamp;
    c.log = log_line;
    c.regulatory = regulatory;
    c.wifi = network_port(net);
    c.wifi_config = (Matter_Wifi_Config_T){.max_networks = 1, .scan_seconds = 20, .connect_seconds = 30,
                                           .data_version = 1, .token_seed = 1,
                                           .thread_version = otThreadGetVersion()};
    c.storage = place_port();
    c.boot_reason = 1;
    c.reboot = true;
    c.iface = (Matter_Diagnostics_Interface_T){.name = "thread", .name_size = 6, .type = 4, .operational = true,
                                               .reachable4 = -1, .reachable6 = -1};
    memcpy(c.iface.hardware, otLinkGetExtendedAddress(net), 8);
    c.attestation.identity = (Matter_Opcreds_Config_T){.dac = {id_dac, sizeof id_dac}, .pai = {id_pai, sizeof id_pai},
                                                       .certification_declaration = {id_cd, sizeof id_cd}};
    c.attestation.trusted_paa = (Matter_Der_T){id_paa, sizeof id_paa};
    c.attestation.dac_private = id_dac_key;
    runtime = matter_runtime_new(&c, PIN, now());
    NEED(runtime);

    uint32_t seed;
    otPlatEntropyGet((uint8_t *)&seed, 4);
    light = matter_lab_rgb_new(seed, now());
    NEED(light && matter_lab_rgb_attach(light, matter_runtime_root(runtime)) == MATTER_OK);
    NEED(matter_runtime_set_resumption(runtime, MATTER_CASE_RESUMPTION_CHIP) == MATTER_OK);

    Matter_T owner = matter_new(NULL);
    NEED(owner && matter_start(owner) == MATTER_OK);
    Matter_Udp_Port_T port = {NULL, udp_open, udp_close, udp_out, udp_cancel, udp_gone};
    Matter_Udp_Listener_T listener = {NULL, received, was_sent};
    udp = matter_udp_new(owner, &port, &listener);
    NEED(udp && matter_udp_start(udp) == MATTER_OK);
    Matter_Events_Port_T e = {NULL, event_load, event_store};
    Matter_Events_T events = matter_events_new(&e);
    NEED(events);
    NEED(matter_runtime_start(runtime, owner, udp, events) == MATTER_OK);

    // Not from the serial number: the border router keeps a name for the key that registered it, and
    // "factoryreset" makes a new key. This address is new then too
    static char host[17];
    const otExtAddress *x = otLinkGetExtendedAddress(net);
    for (int i = 0; i < 8; i++)
        snprintf(host + 2 * i, 3, "%02X", x->m8[i]);
    otSrpClientSetCallback(net, srp_news, NULL);
    otSrpClientSetHostName(net, host);
    otSrpClientEnableAutoHostAddress(net);
    otSrpClientEnableAutoStartMode(net, NULL, NULL);
    printf("matter: started in %lu ms, %lu bytes in the flash\n", (uint32_t)(now() - t), place_used());
}

void app_poll(otInstance *ot) {
    static uint64_t next;
    static uint32_t shown = ~0u;
    if (failed)
        return;
    if (!runtime) {
        // Not in the first seconds, so that the console sees the start. The network comes from the console
        if (now() > 3000 && otDatasetIsCommissioned(ot))
            start(ot);
        return;
    }
    bool busy = first || sent;
    udp_poll();
    if (!busy && now() < next)
        return;
    next = now() + 10;
    matter_lab_rgb_process(light, now());
    Matter_Result_T r = matter_runtime_process(runtime, now());
    static Matter_Result_T was = MATTER_OK;
    if (r != was && r != MATTER_OK && r != MATTER_PENDING)
        printf("matter: process: %d\n", r);
    was = r;
    uint8_t rgb[3];
    uint32_t g;
    if (matter_lab_rgb_pixels(light, rgb, &g) && g != shown) {
        shown = g;
        bool lit = rgb[0] | rgb[1] | rgb[2];
        led(lit);
        printf("matter: light %s\n", lit ? "on" : "off");
        matter_runtime_changed(runtime);
    }
    services_poll();
    if (matter_runtime_reset_ready(runtime)) {
            sleep_ms(50);
        watchdog_reboot(0, 0, 0);
    }
}

void app_forget(void) { place_forget(); }  // matter-c has a copy of the key of the network
