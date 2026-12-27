// Wi-Fi frames with the modem of the CYW43439, without its firmware and without microcode. Receives
// 1 to 54 Mb/s, acknowledges what is for us, sends at 1 Mb/s when the channel is free, and repeats
// until it is acknowledged. Encrypts with CCMP, the AES of WPA2, if a key was set for the other
// side. There is no network here, no access point.
//
// The MAC puts a frame that comes in into the shared memory while it is still on air. The CPU reads
// along, so at the end of the frame the checksum is known and the acknowledgement lies ready. The
// MAC starts it 10 us after the frame by itself.
#include <string.h>
#include "cyw_radio.h"
#include "frame.h"
#include "rom.h"

enum {
    BUFFER = 0x100,  // in the shared memory, in 16-bit words
    ROOM = 512,      // bytes there, the MAC puts no more. Longer frames count as broken
    HEAD = 8,        // 2 bytes nobody needs and the PLCP header
    ACK_AT = 0,      // in the sample memory, in bytes
    FRAME_AT = 64,
    ANSWER = MAC_TX_CONTROL_START_M | MAC_TX_CONTROL_CHECKSUM_M,
    SIGNAL = MAC_RX_STATUS_SIGNAL_M,
    HEADER = MAC_RX_STATUS_HEADER_M,
};

CYW_QUEUE(wlan_frame_t, frames, 16);
CYW_SHARED(wlan_count_t, count);
static uint8_t me[6];
static uint32_t crcs[256];
static bool runs;

static uint32_t crc(uint32_t c, const uint8_t *p, uint32_t bytes) {
    while (bytes--)
        c = c >> 8 ^ crcs[(c ^ *p++) & 255];
    return c;
}

// ---- transmitter -------------------------------------------------------------------------------

// w: the PLCP header and the frame without its checksum. From now on only MAC_TX_CONTROL is missing
static void load(uint32_t at, const uint32_t *w, uint32_t bytes, bool ofdm) {
    // not cyw_radio_play_load(): that ends a capture, and with it the way to the transmitter
    for (uint32_t i = 0; i < bytes; i += 4) {
        REG32(MAC_SAMPLE_ADDR) = at + i;
        REG32(MAC_SAMPLE_DATA) = *w++;
    }
    REG16(MAC_TX_CONTROL) = 0;
    REG16(MAC_TX_MOVE) = 0;
    REG16(MAC_TX_RATE) = ofdm ? 0x41 : 0x40;
    REG16(MAC_TX_OFDM) = 2;  // 6 Mb/s
    REG16(MAC_TX_FROM) = at / 4;
    REG16(MAC_TX_BYTES) = bytes;
    REG16(MAC_TX_MOVE) = 0x826;
}

static void header(uint8_t *p, uint32_t bytes) {  // PLCP of 1 Mb/s, the MAC adds its checksum
    p[0] = 10, p[1] = 4, p[2] = bytes * 8, p[3] = bytes * 8 >> 8, p[4] = p[5] = 0;
}

static bool on_air(uint32_t us) {  // false = it did not get there in this time
    uint32_t t = cyw_time_us();
    while (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
        if (cyw_time_us() - t > us) {
            REG16(MAC_TX_CONTROL) = 0;
            if (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
                return false;
        }
    while (REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M && cyw_time_us() - t < us + 10000) {
    }
    count.sent++;
    return true;
}

// ---- encryption --------------------------------------------------------------------------------
// A frame that is encrypted: 24 bytes of header, 8 with its number, the content, 8 that prove it

enum { MAC_HEAD = 24, NUMBER = 8, PROOF = 8 };

static struct {
    uint8_t address[6];
    uint32_t schedule[60], rounds;
    uint8_t number[6];  // of the last frame we sent, highest byte first
} keys[WLAN_KEYS];

static int key_of(const uint8_t *address) {  // -1 = none
    for (int i = 0; i < WLAN_KEYS; i++)
        if (keys[i].rounds && !memcmp(keys[i].address, address, 6))
            return i;
    return -1;
}

static void aes(int k, uint8_t *block) {
    CYW_ROM(ROM_AES_ENCRYPT, (uint32_t)keys[k].schedule, keys[k].rounds, (uint32_t)block,
            (uint32_t)block);
}

// f: header and number are there. Turns `n` bytes of content over, returns if the proof fits.
// Encrypting writes the proof
static bool ccm(int k, uint8_t *f, uint32_t n, bool encrypt) {
    uint8_t mac[16] __attribute__((aligned(4))), a[32] __attribute__((aligned(4))) = {0, 22};
    uint8_t nonce[13] = {0}, stream[16] __attribute__((aligned(4))), *p = f + MAC_HEAD + NUMBER;
    memcpy(nonce + 1, f + 10, 6);
    static const uint8_t order[6] = {7, 6, 5, 4, 1, 0};
    for (int i = 0; i < 6; i++)
        nonce[7 + i] = f[MAC_HEAD + order[i]];
    mac[0] = 0x59, mac[14] = n >> 8, mac[15] = n;
    memcpy(mac + 1, nonce, 13);
    a[2] = f[0] & 0x8f, a[3] = f[1] & 0xc7;  // what must not change on the way
    memcpy(a + 4, f + 4, 18);
    a[22] = f[22] & 0x0f;
    aes(k, mac);
    for (int j = 0; j < 32; j++) {
        mac[j & 15] ^= a[j];
        if ((j & 15) == 15)
            aes(k, mac);
    }
    for (uint32_t at = 0, i = 1; at < n; at += 16, i++) {
        uint32_t m = n - at < 16 ? n - at : 16;
        stream[0] = 1, stream[14] = i >> 8, stream[15] = i;
        memcpy(stream + 1, nonce, 13);
        aes(k, stream);
        for (uint32_t j = 0; j < m; j++) {
            uint8_t before = p[at + j];
            p[at + j] ^= stream[j];
            mac[j] ^= encrypt ? before : p[at + j];
        }
        aes(k, mac);
    }
    memset(stream, 0, 16);
    stream[0] = 1;
    memcpy(stream + 1, nonce, 13);
    aes(k, stream);
    uint8_t other = 0;
    for (int j = 0; j < PROOF; j++) {
        uint8_t v = mac[j] ^ stream[j];
        if (encrypt)
            p[n + j] = v;
        else
            other |= v ^ p[n + j];
    }
    return !other;
}

// ---- receiver ----------------------------------------------------------------------------------

static void drop(void) {  // makes room for the next one
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

static bool wants_answer(const uint8_t *f) {
    return !memcmp(f + 4, me, 6) && (f[0] & 0x0c) != 4;  // for us, and no control frame
}

// p: the PLCP header. Its first byte is not enough: 12 Mb/s with some lengths looks like 1 Mb/s
static bool is_ofdm(const uint8_t *p) {
    return !(p[2] >> 2 | p[3] | p[4] | p[5]);  // the others have their time and a checksum there
}

static void load_ack(const uint8_t *in) {
    static uint32_t w[4];
    uint8_t *p = (uint8_t *)w;
    bool ofdm = is_ofdm(in + 2);
    memset(w, 0, sizeof w);
    if (ofdm) {
        uint32_t v = 0xb | 14 << 5;  // 6 Mb/s, 14 bytes with the checksum
        w[0] = v | (__builtin_popcount(v) & 1) << 17;
    } else
        header(p, 14);
    p[6] = 0xd4;
    memcpy(p + 10, in + HEAD + 10, 6);  // to the sender
    load(ACK_AT, w, 16, ofdm);
}

enum { NOTHING, HEARD, ACK };

// One look. If a frame is on air, it stays until that has ended and is answered
static int hear(void) {
    static uint32_t w[ROOM / 4 + 1];
    const uint8_t *b = (const uint8_t *)w, *f = b + HEAD;
    uint32_t s = REG16(MAC_RX_STATUS), t = cyw_time_us(), i = 0, bytes, c = ~0u;
    bool loaded = false;
    int8_t dbm;
    if (!(s & SIGNAL))
        return NOTHING;
    while ((s & (SIGNAL | HEADER)) == SIGNAL)
        s = REG16(MAC_RX_STATUS);
    if (!(s & SIGNAL))
        return HEARD;
    REG16(MAC_RX_TO) = BUFFER;
    REG16(MAC_RX_MOST) = ROOM;
    REG16(MAC_RX_QUEUE) = 0x40;
    for (bool more = true;;) {
        if (more)
            more = REG16(MAC_RX_STATUS) & SIGNAL && cyw_time_us() - t < 25000;
        bytes = REG16(MAC_RX_BYTES) + 2;
        if (!more && (bytes < HEAD + 14 || bytes > ROOM)) {
            drop();
            return HEARD;
        }
        if (i == (HEAD + 16) / 4 && !loaded && wants_answer(f)) {
            load_ack(b);
            loaded = true;
        } else if (4 * i + (more ? 6 : 0) < bytes && i < ROOM / 4) {  // the last are on their way
            REG32(MAC_MEM_ADDR) = 0x10000 | (BUFFER / 2 + i);
            w[i] = REG32(MAC_MEM_DATA);
            uint32_t k = bytes - 4 * i;
            if (i >= HEAD / 4)
                c = crc(c, b + 4 * i, k < 4 ? k : 4);
            i++;
        } else if (!more)
            break;
    }
    dbm = REG16(MAC_RX_RSSI);
    bool good = c == 0xdebb20e3;  // what is left when the checksum is included and right
    if (good && loaded)
        REG16(MAC_TX_CONTROL) = ANSWER;
    drop();
    if (!good) {
        count.bad++;
        return HEARD;
    }
    count.good++;
    if (loaded && on_air(100))
        count.acknowledged++;
    if (f[0] == 0xd4)
        return !memcmp(f + 4, me, 6) ? ACK : HEARD;

    bytes -= HEAD + 4;
    if (f[0] != 0xd0 || bytes < 25 || bytes > WLAN_MOST || !(loaded || f[4] & 1))
        return HEARD;
    static uint8_t last[8];
    uint8_t now[8];
    memcpy(now, f + 10, 6);  // sender and number
    memcpy(now + 6, f + 22, 2);
    if (f[1] & 8 && !memcmp(now, last, 8)) {  // our answer got lost
        count.again++;
        return HEARD;
    }
    memcpy(last, now, 8);
    static wlan_frame_t m;
    m.us = cyw_time_us(), m.rate = b[2], m.dbm = dbm;
    memcpy(m.data, f, bytes);
    int k = loaded ? key_of(f + 10) : -1;
    bool hidden = f[1] & 0x40;
    m.proven = hidden;  // if the proof is wrong it does not get to the Pico
    if (hidden || k >= 0) {  // who has a key has to use it
        if (!hidden || k < 0 || bytes < MAC_HEAD + NUMBER + PROOF + 1 ||
            !ccm(k, m.data, bytes - MAC_HEAD - NUMBER - PROOF, false)) {
            count.wrong_key++;
            return HEARD;
        }
        bytes -= NUMBER + PROOF;
        memmove(m.data + MAC_HEAD, m.data + MAC_HEAD + NUMBER, bytes - MAC_HEAD);
    }
    // To the Pico go only "action frames" of a maker, 127, to us or to everybody: ESP-NOW
    m.bytes = bytes;
    if (m.data[MAC_HEAD] == 127)
        cyw_push(frames, &m);
    return HEARD;
}

// ---- for the Pico ------------------------------------------------------------------------------

CYW_CALL(int, tune, uint32_t channel) {  // 1 to 13
    int e = cyw_radio_tune(2407 + 5 * channel);
    drop();
    return e < 0 ? e : CYW_OK;
}

CYW_CALL(int, start, const uint8_t address[6], uint32_t channel, int dbm) {
    int e = cyw_radio_start();
    if (e)
        return e;
    memcpy(me, address, 6);
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0);
        crcs[i] = v;
    }
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
    REG16(MAC_CRYPTO) = 0x100;  // nothing is encrypted; without this nothing is sent
    REG16(MAC_TX_AUX) = 0xc0;
    REG16(MAC_IFS_CONTROL) = 0x0f07;
    REG16(MAC_EIFS) = 42 * 8;  // 50 us between frames
    REG16(MAC_BACKOFF_CONTROL) = MAC_BACKOFF_CONTROL_ON_M;
    cyw_radio_power(dbm);
    e = tune(channel);
    runs = !e;
    return e;
}

CYW_CALL(void, key, const wlan_key_t *k, uint32_t place) {
    static const uint8_t none[6];
    if (place >= WLAN_KEYS)
        return;
    memcpy(keys[place].address, k->address, 6);
    memcpy(keys[place].number, k->first, 6);
    keys[place].rounds = 0;
    if (memcmp(k->address, none, 6))
        keys[place].rounds =
            CYW_ROM(ROM_AES_KEY_ENCRYPT, (uint32_t)keys[place].schedule, (uint32_t)k->key, 128);
}

// one block, to make keys out of keys
CYW_CALL(void, block, const uint8_t key[16], const uint8_t from[16], uint8_t to[16]) {
    static uint32_t schedule[60];
    uint32_t rounds = CYW_ROM(ROM_AES_KEY_ENCRYPT, (uint32_t)schedule, (uint32_t)key, 128);
    CYW_ROM(ROM_AES_ENCRYPT, (uint32_t)schedule, rounds, (uint32_t)from, (uint32_t)to);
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

// f: from the frame control on, without the checksum. Encrypted if there is a key for the
// receiver, at most WLAN_MOST - 16 bytes then. Returns how many times it was on air until it was
// acknowledged, 0 = never. A frame to everybody goes once and returns 1
CYW_CALL(int, send, const uint8_t f[WLAN_MOST], uint32_t bytes, uint32_t tries) {
    static uint32_t w[(WLAN_MOST + 6) / 4 + 1];
    uint8_t *p = (uint8_t *)w;
    memcpy(p + 6, f, bytes);
    int key = key_of(f + 4);
    if (key >= 0) {
        uint8_t *h = p + 6, *u = keys[key].number;
        for (int i = 5; i >= 0 && !++u[i]; i--) {
        }
        memmove(h + MAC_HEAD + NUMBER, h + MAC_HEAD, bytes - MAC_HEAD);
        h[1] |= 0x40;
        const uint8_t number[NUMBER] = {u[5], u[4], 0, 0xe0, u[3], u[2], u[1], u[0]};
        memcpy(h + MAC_HEAD, number, NUMBER);
        ccm(key, h, bytes - MAC_HEAD, true);
        bytes += NUMBER + PROOF;
    }
    header(p, bytes + 4);
    for (uint32_t k = 1; k <= tries; k++) {
        if (k == 2)
            p[7] |= 8;  // "again"
        uint32_t t = cyw_time_us();
        bool out;
        do {
            do
                listen();
            while (REG16(MAC_BACKOFF) && cyw_time_us() - t < 50000);
            load(FRAME_AT, w, bytes + 6, false);
            REG16(MAC_TX_CONTROL) = ANSWER | MAC_TX_CONTROL_LISTEN_M;
            out = on_air(20);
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
