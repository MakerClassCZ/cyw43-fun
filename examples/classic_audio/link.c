// A reliable two-way stream of bytes over classic Bluetooth between two boards, without the vendor
// firmware. Runs on the Bluetooth CPU. 2-DH1 packets (2 Mb/s, up to 54 bytes) have a checksum and
// are repeated until the other side acknowledges them. One fits in every frame of 1.25 ms; 24000
// bytes a second need 62 % of the frames, the rest is for repeating. Channels with losses are left
// out (AFH).
#include <string.h>
#include "cyw_chip.h"
#include "cyw/regs.h"
#include "shared.h"

// The Bluetooth addresses of the two boards are C6:43:A9 and the LAP. For a second pair in one room
// change both LAPs
enum { LAP_CENTRAL = 0xc15177, LAP_CALLED = 0xc1aa01, UAP = 0xa9, NAP = 0xc643 };
enum { ADDRESS = 1 };  // of the called board in the connection (LT_ADDR)
enum { CHANNELS = 79 };
// The first byte of a packet; the second is its number
enum { DATA = 1, BAD_CHANNELS = 2, NEW_MAP = 3 };
enum { LLID_START = 2, TYPE_NULL = 0, TYPE_POLL = 1, TYPE_2DH1 = 4 };
static volatile link_t *s;  // in the RAM of the Wi-Fi CPU

static uint64_t sync_word(uint32_t lap) {  // the (64,30) code of the Bluetooth specification
    const uint64_t pn = 0x83848D96BBCC54FCull, g = 0x585713DA9ull;
    uint64_t x = (lap | (uint64_t)(lap >> 23 ? 0x13 : 0x2c) << 24) ^ pn >> 34, r = x << 34;
    for (int i = 63; i >= 34; i--)
        if (r >> i & 1)
            r ^= g << (i - 34);
    return (x << 34 | r) ^ pn;
}

static void reset(void) {  // stops the state machine
    REG32(BT_BR_COMMAND) |= 0x80000000;
    cyw_wait_us(2);
    REG32(BT_BR_COMMAND) &= ~0x80000000;
    REG32(BT_BR_COMMAND) = 0;
}

static void command(uint32_t what, uint32_t hop, uint32_t piconet) {
    REG32(BT_BR_HOP) = hop;
    REG32(BT_BR_STATUS) = 7;
    REG32(BT_RADIO_EVENTS) = 7;
    REG32(BT_BR_PICONET) = piconet;
    REG32(BT_BR_COMMAND) = what;
}

// ---- Channels -----------------------------------------------------------------------------------

typedef struct {
    uint32_t bit[3];
} map_t;
static uint16_t visits[CHANNELS], losses[CHANNELS];  // recent ones
static uint32_t avoid_until[CHANNELS];               // ms
static map_t map, next_map;
static uint32_t switch_at;  // number of the frame, 0 = no change is waiting

static bool has(const map_t *m, uint32_t channel) {
    return m->bit[channel / 32] >> channel % 32 & 1;
}

static void use(const map_t *m) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < CHANNELS; i++)
        n += has(m, i);
    map = *m;
    for (int i = 0; i < 3; i++)
        REG32(BT_BR_AFH_MAP + 4 * i) = s->map[i] = m->bit[i];
    REG32(BT_BR_AFH_COUNT) = REG32(BT_BR_AFH_COUNT_2) = s->channels = n;
    REG32(BT_BR_AFH) = 0x61;
}

static void count(uint32_t channel, bool good) {
    if (channel < CHANNELS) {
        visits[channel]++;
        losses[channel] += !good;
    }
}

static void forget(void) {
    memset(visits, 0, sizeof visits);
    memset(losses, 0, sizeof losses);
}

// Once a second: channels that lose more than 1 packet in 25, judged together with 4 neighbours on
// each side, because Wi-Fi is 20 MHz wide and one channel alone is visited only 10 times a second
static map_t bad_channels(void) {
    map_t bad = {{0}};
    for (int i = 0; i < CHANNELS; i++) {
        uint32_t n = 0, lost = 0;
        for (int k = i - 4; k <= i + 4; k++)
            if (k >= 0 && k < CHANNELS)
                n += visits[k], lost += losses[k];
        if (visits[i] && n >= 100 && lost >= 6 && lost * 25 > n)
            bad.bit[i / 32] |= 1u << i % 32;
    }
    for (int i = 0; i < CHANNELS; i++)
        visits[i] -= (visits[i] + 3) / 4, losses[i] -= (losses[i] + 3) / 4;
    return bad;
}

// The central: a bad channel is left out for a minute, then it gets another chance
static void avoid(const map_t *bad) {
    for (uint32_t i = 0; i < CHANNELS; i++)
        if (has(bad, i))
            avoid_until[i] = (cyw_time_ms() + 60000) | 1;
}

static map_t wanted_map(void) {
    map_t m = {{~0u, ~0u, 0x7fff}};
    uint32_t n = CHANNELS;
    if (s->adapt)
        for (uint32_t i = 0; i < CHANNELS; i++) {
            if (avoid_until[i] && (int32_t)(avoid_until[i] - cyw_time_ms()) <= 0)
                avoid_until[i] = 0;
            if (avoid_until[i] && n > 20)  // the specification wants at least 20
                m.bit[i / 32] &= ~(1u << i % 32), n--;
        }
    return m;
}

// ---- Connection ---------------------------------------------------------------------------------

static uint32_t packet[14], packet_bytes;  // the packet to send, the same until it is acknowledged
static uint8_t number, expected;
static map_t report;
static bool report_waits, map_waits;

static bool prepare(void) {  // the next packet; false = nothing to send
    uint8_t *b = (uint8_t *)packet;
    if (map_waits) {  // both sides change the channels in the same frame
        map_waits = false;
        switch_at = ((REG32(BT_BR_CLOCK) >> 2) + 240) & 0x3ffffff;
        b[0] = NEW_MAP;
        memcpy(b + 4, &next_map, 12);
        memcpy(b + 16, &switch_at, 4);
        packet_bytes = 20;
    } else if (report_waits) {
        report_waits = false;
        b[0] = BAD_CHANNELS;
        memcpy(b + 4, &report, 12);
        packet_bytes = 16;
    } else if (s->in - s->out >= LINK_PART) {
        uint32_t out = s->out;
        b[0] = DATA;
        for (uint32_t i = 0; i < LINK_PART; i += 4)
            *(uint32_t *)(b + 4 + i) = *(volatile uint32_t *)(s->send + (out + i) % LINK_RING);
        s->out = out + LINK_PART;
        packet_bytes = 4 + LINK_PART;
    } else {
        return false;
    }
    b[1] = number++;
    return true;
}

static bool usable(const map_t *m) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < CHANNELS; i++)
        n += has(m, i);
    return n >= 20 && !(m->bit[2] >> 15);
}

static void take(const uint32_t *words, uint32_t clock) {  // a new packet of the other side
    const uint8_t *b = (const uint8_t *)words;
    s->gaps += (uint8_t)(b[1] - expected);
    expected = b[1] + 1;
    if (b[0] == DATA) {
        uint32_t got = s->got;
        for (uint32_t i = 0; i < LINK_PART; i += 4)
            *(volatile uint32_t *)(s->hear + (got + i) % LINK_RING) = words[1 + i / 4];
        s->got = got + LINK_PART;
    } else if (b[0] == BAD_CHANNELS && s->central) {
        map_t bad;
        memcpy(&bad, b + 4, 12);
        avoid(&bad);
    } else if (b[0] == NEW_MAP && !s->central) {
        map_t new;
        uint32_t at;
        memcpy(&new, b + 4, 12);
        memcpy(&at, b + 16, 4);
        if (usable(&new) && ((at - clock) & 0x3ffffff) <= 240) {
            next_map = new;
            switch_at = at;
        }
    }
}

static uint32_t afh_reset[3];  // BR_AFH, BR_AFH_COUNT and BR_AFH_COUNT_2 after reset

static void connection(bool central) {
    uint32_t sequence = 1, acknowledge = 0, last_sequence = 2;
    uint32_t heard = cyw_time_ms(), second = heard, warm = 0;
    bool loaded = false, on_air = false, ready = false;
    const uint32_t idle = central ? 0x400 | TYPE_POLL << 3 : TYPE_NULL << 3;
#define SEND_HEADER()                                                                              \
    (REG32(BT_BR_SEND_HEADER) = (loaded ? 9 << 10 | TYPE_2DH1 << 3 : idle) | sequence << 9 |       \
                                acknowledge << 8 | 0x80 | ADDRESS)
    const uint32_t offset = central ? 0 : REG32(BT_BR_CLOCK_USED);  // to the clock of the central
    number = expected = 0;
    switch_at = report_waits = map_waits = 0;
    while (cyw_time_ms() - heard < 500) {
        uint32_t events = REG32(BT_RADIO_EVENTS) & 7;
        if (!events)
            continue;
        REG32(BT_RADIO_EVENTS) = events;
        uint32_t clock = (REG32(BT_BR_CLOCK) + offset) >> 2 & 0x3ffffff;  // in frames
        if (events & BT_RADIO_EVENTS_SENT_M) {
            on_air = loaded;
            acknowledge = 0;  // valid once: a packet we do not hear must not be acknowledged
            SEND_HEADER();
        }
        if (switch_at && events & (central ? BT_RADIO_EVENTS_DONE_M : BT_RADIO_EVENTS_SENT_M) &&
            (int32_t)((clock + 1 - switch_at) << 6) >= 0) {
            switch_at = 0;
            use(&next_map);
        }
        if (!(events & BT_RADIO_EVENTS_DONE_M))
            continue;

        uint32_t result = REG32(BT_BR_RESULT), header = REG32(BT_BR_HEADER);
        uint32_t channel = REG32(BT_BR_CHANNEL) - 2, words[14];
        // Without the last condition a damaged header passes now and then, and a false
        // acknowledgement in it loses a packet
        bool good = result & BT_BR_RESULT_HEADER_M && !(result & BT_BR_RESULT_HEADER_BAD_M) &&
                    (header & 7) == ADDRESS && header & BT_BR_HEADER_GOOD_M;
        bool data = good && (header >> 3 & 15) == TYPE_2DH1, fresh = false;
        if (good) {
            if (cyw_time_ms() - heard > 50)
                forget();  // silence on all channels says nothing about them
            heard = cyw_time_ms();
            if (++warm == 30)
                s->connected = 1, s->connections++;
            if (on_air && header >> 8 & 1) {  // our packet arrived
                sequence ^= 1;
                loaded = on_air = false;
            }
            if (data) {
                acknowledge = !!(result & BT_BR_RESULT_GOOD_M);
                fresh = acknowledge && (header >> 9 & 1) != last_sequence;
            }
        }
        // the answer is due about 200 us from now
        if (loaded) {
            s->again += on_air;
        } else if (ready) {
            for (uint32_t i = 0; i < packet_bytes; i += 4)
                REG32(BT_BR_SEND + i) = packet[i / 4];
            REG32(BT_BR_SEND_LENGTH) = packet_bytes << 3 | 4 | LLID_START;
            loaded = true;
            ready = false;
            s->packets++;
        }
        on_air = false;
        SEND_HEADER();
        if (fresh) {
            last_sequence = header >> 9 & 1;
            for (uint32_t i = 0; i < 4 + LINK_PART; i += 4)
                words[i / 4] = REG32(BT_BR_HEARD + i);
            take(words, clock);
        }
        if (warm >= 30) {
            s->frames++;
            s->lost += !good;
            s->damaged += data && !acknowledge;
            count(channel, good && (!data || acknowledge));
            if (!ready)
                ready = prepare();
        }
        if (cyw_time_ms() - second >= 1000) {
            second += 1000;
            map_t bad = cyw_time_ms() - heard > 50 ? (map_t){{0}} : bad_channels();
            if (!central) {
                report = bad;
                report_waits = bad.bit[0] | bad.bit[1] | bad.bit[2];
            } else if (!switch_at) {
                avoid(&bad);
                next_map = wanted_map();
                map_waits = next_map.bit[0] != map.bit[0] || next_map.bit[1] != map.bit[1] ||
                            next_map.bit[2] != map.bit[2];
            }
        }
    }
    reset();
    s->connected = 0;
}

static void all_channels(void) {  // a call uses fixed channels: with AFH on it fails
    REG32(BT_BR_PACKET_TABLE) = 1;  // basic rate; EDR only for the connection
    map = (map_t){{~0u, ~0u, 0x7fff}};
    for (int i = 0; i < 3; i++)
        REG32(BT_BR_AFH_MAP + 4 * i) = map.bit[i];
    s->channels = CHANNELS;
    REG32(BT_BR_AFH) = afh_reset[0];
    REG32(BT_BR_AFH_COUNT) = afh_reset[1];
    REG32(BT_BR_AFH_COUNT_2) = afh_reset[2];
    forget();
}

static void move_clock(int us, uint32_t ticks) {
    REG32(BT_BR_CLOCK_MOVE) = 0;
    cyw_wait_us(20);  // without it the move is lost now and then
    REG32(BT_BR_CLOCK_ADD_US) = us < 0 ? 312 + us : us;
    REG32(BT_BR_CLOCK_ADD) = (us < 0 ? ticks - 1 : ticks) & 0xfffffff;
    REG32(BT_BR_CLOCK_MOVE) = 5;
    cyw_wait_us(50);
}

// BR_CLOCK_US at the end of a page shows the phase of our clock. A page needs 25 to 60 there, the
// connection after it 74 to 92; outside of that the other side does not hear us.
enum { PHASE_PAGE = 45, PHASE_CONNECTION = 81 };

static void call(void) {  // pages the other board and runs the connection
    static int phase = 70;  // what the next page would show; 70 after reset
    uint64_t peer = sync_word(LAP_CALLED);
    uint32_t start = cyw_time_ms(), answering = 0;
    REG32(BT_BR_SELECT) = 0;
    move_clock(PHASE_PAGE - phase, 0);
    phase = PHASE_PAGE;
    REG32(BT_BR_CLOCK_USED) = 0;  // the last call left the clock of the connection one frame off
    REG32(BT_LE_CLOCK) = 0x84;
    REG32(BT_LE_CLOCK) = 0x86;
    cyw_wait_us(700);
    REG32(BT_LE_CLOCK) = 4;
    REG32(BT_BR_TARGET_UAP) = UAP;
    REG32(BT_BR_TARGET_SYNC) = (uint32_t)peer;
    REG32(BT_BR_TARGET_SYNC + 4) = peer >> 32 & 0x3ffffff;
    REG32(BT_BR_INQUIRY_ANSWER) = 0x60;  // the other side gets ADDRESS
    command(0x820000, 0, 2);
    for (;;) {
        uint32_t status = REG32(BT_BR_STATUS);
        if (answering && status & BT_BR_STATUS_DONE_M)
            break;
        answering |= status & BT_BR_STATUS_ANSWERING_M;
        if (cyw_time_ms() - start > 2600)
            return;
    }
    reset();
    REG32(BT_LE_CLOCK) = 0x84;  // central
    REG32(BT_BR_SEND_HEADER) = 0x680 | TYPE_POLL << 3 | ADDRESS;
    (void)REG32(BT_BR_CLOCK);  // this read also takes the value of BR_CLOCK_US
    move_clock(PHASE_CONNECTION - (int)REG32(BT_BR_CLOCK_US), -4);  // and one frame back
    phase = PHASE_CONNECTION - 6;  // every page loses 6 us
    REG32(BT_BR_PACKET_TABLE) = 0;
    use(&map);
    command(0x800001, 1, 0);
    connection(true);
}

static void listen(void) {  // one page scan window; runs the connection if the other board calls
    uint32_t start = cyw_time_ms(), answering = 0, fhs[5];
    REG32(BT_BR_SCAN_PHASE) = REG32(BT_BR_CLOCK) >> 12 & 31;
    command(0x800300, 0x24, 1);
    for (;;) {
        uint32_t status = REG32(BT_BR_STATUS);
        answering |= status & BT_BR_STATUS_ANSWERING_M;
        if (answering && (status & BT_BR_STATUS_DONE_M || !(status & BT_BR_STATUS_ANSWERING_M)))
            break;
        if ((status & BT_BR_STATUS_DONE_M && !answering) || cyw_time_ms() - start > 30)
            return;
    }
    for (int i = 0; i < 5; i++)
        fhs[i] = REG32(BT_BR_HEARD + 4 * i);
    if ((fhs[1] >> 2 & 0xffffff) != LAP_CENTRAL)
        return;  // only the other board
    REG32(BT_BR_SELECT) = 1;
    REG32(BT_BR_PEER_UAP) = fhs[2] & 0xff;
    reset();
    REG32(BT_BR_PEER_SYNC) = fhs[0];
    REG32(BT_BR_PEER_SYNC + 4) = fhs[1] & 0x3ffffff;
    REG32(BT_BR_SEND_HEADER) = 0x80 | ADDRESS;
    REG32(BT_BR_PACKET_TABLE) = 0;
    use(&map);
    command(0x800100, 0x25, 1);
    connection(false);
}

CYW_CALL(void, start, uint32_t where) {
    volatile link_t *l = CYW_WIFI_RAM(where);
    uint32_t lap = l->central ? LAP_CENTRAL : LAP_CALLED;
    uint64_t own = sync_word(lap);
    REG32(BT_RADIO_WAKE) |= 0x200;
    cyw_wait_ms(5);
    REG32(BT_BR_OWN_SYNC) = (uint32_t)own;
    REG32(BT_BR_OWN_SYNC + 4) = own >> 32 & 3;
    REG32(BT_BR_ADDRESS) = lap | UAP << 24;
    REG32(BT_BR_ADDRESS + 4) = NAP;
    REG32(BT_BR_WINDOW) = 11250;
    REG32(BT_BR_FHS_HEADER) = 0x290;
    afh_reset[0] = REG32(BT_BR_AFH);
    afh_reset[1] = REG32(BT_BR_AFH_COUNT);
    afh_reset[2] = REG32(BT_BR_AFH_COUNT_2);
    s = l;
}

void cyw_loop(void) {
    if (!s)
        return;
    reset();
    all_channels();
    if (s->central)
        call();
    else
        listen();
}
