// Receives the beacons of Wi-Fi networks with the MAC and the modem of the chip, any rate and
// length. It never sends, not even a question for networks.
#include <string.h>
#include "cyw_rx.h"
#include "beacons_types.h"

enum {
    BUFFER = 0x100,
    HEAD = 8,
    SEEN = 32,
    MOST = 1600,
    DWELL = 120000
};  // us; a beacon comes every 102 ms

CYW_QUEUE(beacon_t, beacons, 32);
CYW_SHARED(beacon_count_t, count);
static uint32_t wanted, since, crcs[256];
static bool on;
static uint8_t room[CYW_RX_FRAME + MOST] __attribute__((aligned(16)));

static uint32_t crc(const uint8_t *p, uint32_t bytes) {
    uint32_t c = ~0u;
    while (bytes--)
        c = c >> 8 ^ crcs[(c ^ *p++) & 255];
    return c;
}

static uint32_t length(const uint8_t *p) {  // of a frame with its checksum, from the PLCP header
    if (!(p[2] >> 2 | p[3] | p[4] | p[5]))  // 6 to 54 Mb/s
        return (p[0] | p[1] << 8 | p[2] << 16) >> 5 & 0xfff;
    return (p[2] | p[3] << 8) * p[0] / 80 - (p[0] == 110 && p[1] & 0x80);
}

static uint32_t rsn(const uint8_t *p, const uint8_t *end) {  // which keys the network takes
    uint32_t s = 0;
    if (p + 8 > end)
        return WPA2;
    p += 6;  // version, cipher for everybody
    p += 2 + 4 * (p[0] | p[1] << 8);
    if (p + 2 > end)
        return WPA2;
    int n = p[0] | p[1] << 8;
    for (p += 2; n-- && p + 4 <= end; p += 4) {
        uint32_t k = p[3];
        s |= k == 2 || k == 4 || k == 6                         ? WPA2
             : k == 8 || k == 9 || k == 24 || k == 25           ? WPA3
             : k == 1 || k == 3 || k == 5 || k == 11 || k == 12 ? ENTERPRISE
             : k == 18                                          ? OWE
                                                                : 0;
    }
    return s;
}

static void parse(const uint8_t *f, uint32_t bytes, int dbm) {
    static const uint8_t wpa[4] = {0, 0x50, 0xf2, 1};
    const uint8_t *end = f + bytes - 4, *p = f + 36;
    beacon_t b = {.channel = count.channel, .dbm = dbm};
    memcpy(b.bssid, f + 16, 6);
    for (; p + 2 <= end && p + 2 + p[1] <= end; p += 2 + p[1]) {
        uint32_t n = p[1];
        if (p[0] == 0 && n <= 32) {
            b.length = n;
            memcpy(b.name, p + 2, n);
        } else if (p[0] == 3 && n == 1 && p[2] >= 1 && p[2] <= 13)
            b.channel = p[2];  // a strong one is also heard beside its channel
        else if (p[0] == 48)
            b.security |= rsn(p + 2, p + 2 + n);
        else if (p[0] == 221 && n >= 4 && !memcmp(p + 2, wpa, 4))
            b.security |= WPA;
    }
    if (!b.security && f[34] & 0x10)
        b.security = WEP;
    cyw_push(beacons, &b);
}

static void drop(void) {
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

static void hear(void) {  // a frame is on air
    static uint32_t w[SEEN / 4];
    const uint8_t *b = (const uint8_t *)w;
    uint32_t t = cyw_time_us(), s;
    do
        s = REG16(MAC_RX_STATUS);
    while ((s & (MAC_RX_STATUS_SIGNAL_M | MAC_RX_STATUS_HEADER_M)) == MAC_RX_STATUS_SIGNAL_M);
    if (!(s & MAC_RX_STATUS_SIGNAL_M))
        return;
    REG16(MAC_RX_TO) = BUFFER;
    REG16(MAC_RX_MOST) = 512;
    REG16(MAC_RX_QUEUE) = 0x40;
    while (REG16(MAC_RX_BYTES) < SEEN && REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M) {
    }
    for (uint32_t i = 0; i < SEEN / 4; i++) {
        REG32(MAC_MEM_ADDR) = 0x10000 | (BUFFER / 2 + i);
        w[i] = REG32(MAC_MEM_DATA);
    }
    uint32_t bytes = length(b + 2);
    bool go = (b[HEAD] == 0x80 || b[HEAD] == 0x50) && bytes > 40 && bytes <= MOST &&
              REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M;
    if (go)
        cyw_rx_go_on();
    while (REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M && cyw_time_us() - t < 25000) {
    }
    int dbm = (int8_t)REG16(MAC_RX_RSSI);
    if (go) {
        t = cyw_time_us();
        cyw_rx_end();
        while (!cyw_rx_there() && cyw_time_us() - t < 60) {
        }
        if (!cyw_rx_there())
            cyw_rx_start(room, sizeof room);
        else if (crc(room + CYW_RX_FRAME, bytes) == 0xdebb20e3) {
            count.good++;
            parse(room + CYW_RX_FRAME, bytes, dbm);
        } else
            count.bad++;
    }
    drop();
}

static int tune(uint32_t channel) {
    count.channel = channel;
    since = cyw_time_us();
    int e = cyw_radio_tune(2407 + 5 * channel);
    drop();
    return e < 0 ? e : CYW_OK;
}

CYW_CALL(int, start, uint32_t channel) {  // 1 to 13, 0 = all in turn
    int e = cyw_radio_start();
    if (e)
        return e;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0);
        crcs[i] = v;
    }
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
    cyw_rx_start(room, sizeof room);
    wanted = channel;
    on = true;
    return tune(channel ? channel : 1);
}

CYW_CALL(int, channel, uint32_t channel) {
    wanted = channel;
    return tune(channel ? channel : 1);
}

void cyw_loop(void) {
    if (!on)
        return;
    if (!wanted && cyw_time_us() - since > DWELL)
        tune(count.channel % 13 + 1);
    for (int i = 0; i < 100; i++)
        if (REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M) {
            hear();
            return;
        }
}
