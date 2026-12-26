// For tests/board.py: long frames of the Wi-Fi networks around through the DMA, chip/cyw_rx.h.
// Only listens. Also the shortest example of how to receive a frame with it.
#include "cyw_rx.h"

enum { BUFFER = 0x100, HEAD = 8, SEEN = 40, MOST = 1600 };  // words; bytes before the frame, read here
CYW_SHARED(uint32_t, result[5]);  // good, wrong checksum, never came, us until in the RAM, longest

static uint32_t crc(const uint8_t *p, uint32_t bytes) {
    uint32_t c = ~0u;
    while (bytes--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0);
    }
    return c;
}

static uint32_t length(const uint8_t *p) {  // of a frame with its checksum, from the PLCP header
    if (!(p[2] >> 2 | p[3] | p[4] | p[5]))  // 6 to 54 Mb/s; p[0] alone is not enough
        return (p[0] | p[1] << 8 | p[2] << 16) >> 5 & 0xfff;
    return (p[2] | p[3] << 8) * p[0] / 80 - (p[0] == 110 && p[1] & 0x80);
}

static uint8_t room[CYW_RX_FRAME + MOST] __attribute__((aligned(16)));

static void drop(void) {
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

static void hear(void) {  // a frame is on air
    static uint32_t w[SEEN / 4];
    uint32_t t = cyw_time_us(), s, bytes;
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
    bytes = length((uint8_t *)w + 2);
    bool go = bytes > 100 && bytes <= MOST && REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M;
    if (go)
        cyw_rx_go_on();
    while (REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M && cyw_time_us() - t < 25000) {
    }
    if (go) {
        t = cyw_time_us();
        cyw_rx_end();
        while (!cyw_rx_there() && cyw_time_us() - t < 60) {
        }
        if (cyw_rx_there()) {
            result[3] += cyw_time_us() - t;
            bool good = crc(room + CYW_RX_FRAME, bytes) == 0xdebb20e3;
            result[good ? 0 : 1]++;
            if (good && bytes > result[4])
                result[4] = bytes;
        } else {
            result[2]++;
            cyw_rx_start(room, sizeof room);
        }
    }
    drop();
}

CYW_CALL(int, listen, uint32_t channel, uint32_t ms) {
    int e = cyw_radio_start();
    if (e || (e = cyw_radio_tune(2407 + 5 * channel)) < 0)
        return e;
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
    cyw_rx_start(room, sizeof room);
    drop();
    for (int i = 0; i < 5; i++)
        result[i] = 0;
    for (uint32_t t = cyw_time_us(); cyw_time_us() - t < 1000 * ms;)
        if (REG16(MAC_RX_STATUS) & MAC_RX_STATUS_SIGNAL_M)
            hear();
    return CYW_OK;
}

void cyw_loop(void) {
}
