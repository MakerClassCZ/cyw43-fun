// Wi-Fi frames for a client of a WPA2 network, without the firmware of the chip and without
// microcode. The frames are those of examples/espnow_bare/wlan.c, and three things are new: long
// ones come through the DMA (cyw_rx.h), the MAC decrypts them and encrypts what is sent
// (cyw_ccmp.h), and it sends at 24 Mb/s. Joining and all keys are the work of the Pico.
#include <string.h>
#include "cyw_ccmp.h"
#include "frame.h"

enum {
    BUFFER = 0x100,  // in the shared memory, in 16-bit words
    ROOM = 512,      // bytes there, the MAC puts no more. The rest of a long frame needs the DMA
    ASK = 6,         // words, then it is known who gets it
    HEAD = 8,        // 2 bytes nobody needs and the PLCP header
    ACK_AT = 0,      // in the sample memory, in bytes
    FRAME_AT = 64,
    PROOF = 8,       // bytes at the end of an encrypted frame
    HIDDEN = 0x40,   // in the second byte of a frame: it is encrypted
    AGAIN = 8,       // there, too: not the first try
    ANSWER = MAC_TX_CONTROL_START_M | MAC_TX_CONTROL_CHECKSUM_M,
    SIGNAL = MAC_RX_STATUS_SIGNAL_M,
    HEADER = MAC_RX_STATUS_HEADER_M,
};

CYW_QUEUE(wmac_frame_t, frames, 24);
CYW_SHARED(wmac_count_t, count);
static uint8_t me[6], home[6];  // home: the access point, zeros = searching, beacons of everybody
static uint16_t aes_key[8];
static uint8_t key_number;  // 0 = no key
static bool runs;
static uint32_t room[(CYW_RX_FRAME + WMAC_MOST + 20) / 4] __attribute__((aligned(16)));

// ---- checksum ----------------------------------------------------------------------------------

enum { GOOD = 0xdebb20e3 };    // what is left when the checksum is included and right
static uint32_t crcs[4][256];  // four, for a whole word at once

static void crc_begin(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0);
        crcs[0][i] = v;
    }
    for (uint32_t k = 1; k < 4; k++)
        for (uint32_t i = 0; i < 256; i++)
            crcs[k][i] = crcs[k - 1][i] >> 8 ^ crcs[0][crcs[k - 1][i] & 255];
}

static uint32_t crc(uint32_t c, const uint32_t *w, uint32_t bytes) {
    for (; bytes >= 4; bytes -= 4) {
        c ^= *w++;
        c = crcs[3][c & 255] ^ crcs[2][c >> 8 & 255] ^ crcs[1][c >> 16 & 255] ^ crcs[0][c >> 24];
    }
    for (const uint8_t *p = (const uint8_t *)w; bytes; bytes--)
        c = c >> 8 ^ crcs[0][(c ^ *p++) & 255];
    return c;
}

// ---- transmitter -------------------------------------------------------------------------------

typedef struct {
    uint8_t code;   // in the PLCP header
    uint16_t ofdm;  // MAC_TX_OFDM, 0 = 1 Mb/s
} rate_t;
static const rate_t rate_24 = {0x9, 0x1002}, rate_6 = {0xb, 2}, rate_1 = {10, 0};

// w: room for the PLCP header, then the frame without its checksum. `bytes` of the frame on air,
// the last `later` of them come from the MAC. From now on only MAC_TX_CONTROL is missing
static void load(uint32_t at, uint32_t *w, uint32_t bytes, uint32_t later, rate_t r) {
    uint8_t *p = (uint8_t *)w;
    if (r.ofdm) {
        uint32_t v = r.code | (bytes + 4) << 5;
        v |= (__builtin_popcount(v) & 1) << 17;
        memcpy(p, &v, 4), p[4] = p[5] = 0;
    } else {
        uint32_t us = 8 * (bytes + 4);
        p[0] = r.code, p[1] = 4, p[2] = us, p[3] = us >> 8, p[4] = p[5] = 0;
    }
    bytes += 6 - later;
    // not cyw_radio_play_load(): that ends a capture, and with it the way to the transmitter
    for (uint32_t i = 0; i < bytes; i += 4) {
        REG32(MAC_SAMPLE_ADDR) = at + i;
        REG32(MAC_SAMPLE_DATA) = *w++;
    }
    REG16(MAC_TX_CONTROL) = 0;
    REG16(MAC_TX_MOVE) = 0;
    REG16(MAC_TX_RATE) = r.ofdm ? 0x41 : 0x40;
    REG16(MAC_TX_OFDM) = r.ofdm;
    REG16(MAC_TX_FROM) = at / 4;
    REG16(MAC_TX_BYTES) = bytes;
    REG16(MAC_TX_MOVE) = 0x826;
}

static bool on_air(uint32_t us) {  // false = it did not get there in this time
    uint32_t t = cyw_time_us();
    while (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
        if (cyw_time_us() - t > us) {
            REG16(MAC_TX_CONTROL) = 0;
            if (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
                return false;
        }
    while (REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M && cyw_time_us() - t < us + 15000) {
    }
    count.sent++;
    return true;
}

// ---- receiver ----------------------------------------------------------------------------------

static void drop(void) {  // makes room for the next one
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

// p: the PLCP header. Its first byte is not enough: 12 Mb/s with some lengths looks like 1 Mb/s
static bool is_ofdm(const uint8_t *p) {
    return !(p[2] >> 2 | p[3] | p[4] | p[5]);  // the others have their time and a checksum there
}

static uint32_t length(const uint8_t *p) {  // of the frame with its checksum, from the PLCP header
    if (is_ofdm(p))
        return (p[0] | p[1] << 8 | p[2] << 16) >> 5 & 0xfff;
    return (p[2] | p[3] << 8) * p[0] / 80 - (p[0] == 110 && p[1] & 0x80);
}

static bool same(const uint8_t *a, const uint8_t *b) {
    return !memcmp(a, b, 6);
}

static bool searching(void) {
    static const uint8_t none[6];
    return same(home, none);
}

static bool wants_answer(const uint8_t *f) {
    return same(f + 4, me) && (f[0] & 0x0c) != 4;  // for us, and no control frame
}

static void load_ack(const uint8_t *in) {
    static uint32_t w[4];
    uint8_t *p = (uint8_t *)w;
    memset(w, 0, sizeof w);
    p[6] = 0xd4;
    memcpy(p + 10, in + HEAD + 10, 6);  // to the sender
    load(ACK_AT, w, 10, 0, is_ofdm(in + 2) ? rate_6 : rate_1);
}

// What to do with a frame longer than ROOM. Ours are opened by the MAC, so it is known at their end
// if they are good. Others are checked by the CPU, which takes too long for an answer
enum { DROP, OPEN, CHECK };
static int long_one(const uint8_t *b, bool ours) {
    const uint8_t *f = b + HEAD;
    if (length(b + 2) > WMAC_MOST + 4 || !(searching() || same(f + 10, home)))
        return DROP;
    if (ours)
        return key_number && f[1] & HIDDEN ? OPEN : DROP;
    return f[4] & 1 ? CHECK : DROP;
}

enum { NOTHING, HEARD, ACK };

static int give(const uint8_t *f, uint32_t bytes, bool ours, uint8_t opened, int8_t dbm) {
    if (f[0] == 0xd4)
        return same(f + 4, me) ? ACK : HEARD;
    if (bytes < 24 || bytes > WMAC_MOST || (f[0] & 0x0c) == 4 || (f[0] & 0x4c) == 0x48)
        return HEARD;  // the last: data without content
    if (searching() ? f[0] != 0x80 : !same(f + 10, home) || !(ours || f[4] & 1) || same(f + 16, me))
        return HEARD;  // the last: our own, to everybody
    if (ours) {
        static uint8_t last[2];
        if (f[1] & AGAIN && !memcmp(f + 22, last, 2)) {  // our answer got lost
            count.again++;
            return HEARD;
        }
        memcpy(last, f + 22, 2);
    }
    static wmac_frame_t m;
    m.bytes = bytes, m.dbm = dbm, m.opened = opened;
    memcpy(m.data, f, bytes);
    cyw_push(frames, &m);
    return HEARD;
}

// One look. If a frame is on air, it stays until that has ended and is answered
static int hear(void) {
    static uint32_t w[ROOM / 4 + 1];
    const uint8_t *b = (const uint8_t *)w, *f = b + HEAD;
    uint32_t s = REG16(MAC_RX_STATUS), t = cyw_time_us(), i = 0, bytes, c = ~0u;
    bool ours = false, asked = false, good, there = true;
    int way = DROP;
    if (!(s & SIGNAL))
        return NOTHING;
    while ((s & (SIGNAL | HEADER)) == SIGNAL)
        s = REG16(MAC_RX_STATUS);
    if (!(s & SIGNAL))
        return HEARD;
    REG16(MAC_RX_TO) = BUFFER;
    REG16(MAC_RX_MOST) = ROOM;
    REG16(MAC_RX_QUEUE) = 0x40;
    REG32(MAC_MEM_ADDR) = 0x02010000 | BUFFER / 2;  // goes on by itself with every word that is read
    for (bool more = true;;) {
        if (more)
            more = REG16(MAC_RX_STATUS) & SIGNAL && cyw_time_us() - t < 25000;
        if (way != DROP) {
            if (more)
                continue;
            break;
        }
        bytes = REG16(MAC_RX_BYTES) + 2;
        if (!more && (bytes < HEAD + 14 || bytes > ROOM)) {
            drop();
            count.bad++;
            return HEARD;
        }
        uint32_t end = more ? (bytes > 6 ? (bytes - 3) / 4 : 0) : (bytes + 3) / 4;  // the last are on their way
        end = end > ROOM / 4 ? ROOM / 4 : end;
        if (!asked && end > ASK)
            end = ASK;
        if (i == end && !more && asked)
            break;
        for (; i < end; i++) {
            w[i] = REG32(MAC_MEM_DATA);
            uint32_t k = bytes - 4 * i;
            if (i >= HEAD / 4)
                c = crc(c, w + i, k < 4 ? k : 4);
        }
        if (i == ASK && !asked) {
            asked = true;
            ours = wants_answer(f);
            if (ours)
                load_ack(b);
            if (HEAD + length(b + 2) > ROOM)
                way = long_one(b, ours);
            if (way == OPEN)
                cyw_ccmp_go_on(aes_key, is_ofdm(b + 2));
            else if (way == CHECK)
                cyw_rx_go_on();
        }
    }
    if (way == DROP) {
        good = c == GOOD;
        if (good && ours)
            REG16(MAC_TX_CONTROL) = ANSWER;
    } else {
        // If it is good but does not come, it was answered all the same. TCP asks for it again
        good = way == OPEN ? cyw_ccmp_end(ANSWER) : (cyw_rx_end(), true);
        for (t = cyw_time_us(); !(there = cyw_rx_there()) && cyw_time_us() - t < 60;) {
        }
        if (way == OPEN)
            cyw_ccmp_stop();
        f = (const uint8_t *)room + CYW_RX_FRAME, bytes = HEAD + length(b + 2);
    }
    int8_t dbm = REG16(MAC_RX_RSSI);
    drop();
    if (!there) {
        cyw_rx_start(room, sizeof room);
        count.missing++;
        return HEARD;
    }
    if (way == CHECK)
        good = crc(~0u, (const uint32_t *)f, bytes - HEAD) == GOOD;
    if (!good) {
        count.bad++;
        return HEARD;
    }
    count.good++;
    if (ours && on_air(100))
        count.acknowledged++;
    return give(f, bytes - HEAD - 4, ours, way == OPEN ? key_number : 0, dbm);
}

// ---- for the Pico ------------------------------------------------------------------------------

CYW_CALL(int, tune, uint32_t channel) {  // 1 to 13
    int e = cyw_radio_tune(2407 + 5 * channel);
    drop();
    return e < 0 ? e : CYW_OK;
}

CYW_CALL(int, start, const uint8_t address[6], int dbm) {
    int e = cyw_radio_start();
    if (e)
        return e;
    memcpy(me, address, 6);
    crc_begin();
    cyw_rx_start(room, sizeof room);
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
    REG16(MAC_TX_AUX) = 0xc0;
    REG16(MAC_IFS_CONTROL) = 0x0f07;
    REG16(MAC_EIFS) = 42 * 8;  // 50 us between frames
    REG16(MAC_BACKOFF_CONTROL) = MAC_BACKOFF_CONTROL_ON_M;
    cyw_radio_power(dbm);
    e = tune(1);
    runs = !e;
    return e;
}

CYW_CALL(void, slot, bool is_short) {  // as the access point says: 9 or 20 us
    REG16(MAC_SLOT) = 510 + (is_short ? 9 : 20);
    REG16(MAC_EIFS) = (is_short ? 20 : 42) * 8;  // 28 or 50 us between frames
}

CYW_CALL(void, join, const uint8_t address[6]) {  // from now on only this access point; zeros: all
    memcpy(home, address, 6);
    key_number = 0;
}

// for the frames between the access point and us. number: 1 to 255, another one for every key
CYW_CALL(void, key, const uint8_t k[16], uint32_t number) {
    memcpy(aes_key, k, 16);
    key_number = number;
}

// A random number of free slots to wait, so that two devices do not start at once. It is drawn after
// a frame of ours and counts while the next one is prepared, or when the channel was busy. The range
// doubles with each try
static void backoff(uint32_t k) {
    REG16(MAC_BACKOFF) = cyw_cycles() >> 3 & ((16u << (k < 6 ? k - 1 : 5)) - 1);
}

static int listen(void) {
    int what = hear();
    if (what != NOTHING && !REG16(MAC_BACKOFF))
        backoff(1);  // the answer to that frame may follow
    return what;
}

// f: from the frame control on, without the checksum. If it says that it is encrypted, the MAC does
// that, and the last 8 bytes are only their place. fast: begins with 24 Mb/s, else 1. Returns how
// many times it was on air until it was acknowledged, 0 = never. A frame to everybody goes once
CYW_CALL(int, send, const uint8_t f[WMAC_MOST], uint32_t bytes, uint32_t fast) {
    static uint32_t w[(WMAC_MOST + 6) / 4 + 1];
    uint8_t *p = (uint8_t *)w;
    bool hidden = f[1] & HIDDEN;
    if (bytes > WMAC_MOST)
        return 0;
    memcpy(p + 6, f, bytes);
    for (int k = 1; k <= 8; k++) {
        rate_t r = !fast || k > 6 ? rate_1 : k > 4 ? rate_6 : rate_24;
        if (k == 2)
            p[7] |= AGAIN;
        uint32_t t = cyw_time_us();
        bool out;
        do {
            do
                listen();
            while (REG16(MAC_BACKOFF) && cyw_time_us() - t < 50000);
            if (hidden)
                cyw_ccmp_send(aes_key, r.ofdm);
            load(FRAME_AT, w, bytes, hidden ? PROOF : 0, r);
            REG16(MAC_TX_CONTROL) = ANSWER | MAC_TX_CONTROL_LISTEN_M;
            out = on_air(20);
            if (hidden)
                cyw_ccmp_stop();
            if (!out)
                backoff(k);
        } while (!out && cyw_time_us() - t < 50000);
        if (!out)
            continue;
        if (f[4] & 1) {
            backoff(1);
            return k;
        }
        t = cyw_time_us();
        while (cyw_time_us() - t < 250)  // it begins 10 us later, and is seen after 144 more
            if (listen() == ACK) {
                backoff(1);
                return k;
            }
        backoff(k + 1);
    }
    return 0;
}

void cyw_loop(void) {
    if (runs)
        for (int i = 0; i < 100; i++)
            hear();
}
