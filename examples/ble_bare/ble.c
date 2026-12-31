// Bluetooth LE link layer of a device: advertises, accepts one connection and passes the data to
// gatt.c. Runs on the Bluetooth CPU without the vendor firmware. The hardware sends and receives
// packets with their CRC and whitening, answers a good packet after 151 us, numbers and repeats
// packets. The program chooses channels and times and prepares the data.
#include <string.h>
#include "cyw_chip.h"
#include "gatt.h"

#define US(x) ((x) * 48u)  // CPU cycles; all times below are in cycles
#define UNIT  US(1250)     // connections count in units of 1.25 ms

enum {
    ADVERTISING_ADDRESS = 0x8e89bed6,
    ADVERTISING_CRC = 0x555555,
    // LE_CONTROL: the values of an LE test and of a connection, both with whitening
    CONTROL_SEND = 0x1306340,
    CONTROL_ANSWER = 0x1302140,
    START_SEND = 0x80000005,
    START_LISTEN = 0x80000085,
    HEADER_US = 66,  // from the start of a packet to RADIO_EVENTS_HEADER
    LEAD_US = 1000,  // the receiver starts this long before a packet may come
    DATA_MOST = 27,  // bytes of a packet in a connection
};
enum { ADV_IND = 0x00, CONNECT_IND = 0x05, RANDOM_ADDRESS = 0x40 };  // first header byte
enum { CONTINUED = 1, FIRST = 2, CONTROL_PDU = 3 };  // kinds of packets in a connection

typedef struct {
    uint8_t kind, bytes, data[DATA_MOST];
} packet_t;

static const packet_t empty = {CONTINUED, 0, {0}};
static uint32_t advertise_at;
static uint32_t listen_time;  // LE_LISTEN_TIME after reset: how long to wait for an answer

static struct {
    bool on;
    uint32_t interval, timeout, ppm;  // ppm: how wrong both clocks can be together
    uint32_t next, width;  // when the next packet is due, and how much later it may still come
    uint32_t last;         // start of the last good packet
    uint32_t event, missed;
    bool established;
    // channels
    uint8_t map[5], used[37], count, hop, unmapped;
    // changes at a given event
    bool new_timing, new_map;
    uint16_t timing_at, map_at;
    uint8_t timing[11], map_next[5];
    // packets
    packet_t queue[4];
    uint32_t in, out;
    uint8_t slot;        // which of the two send buffers is on its turn, also its sequence number
    bool other_empty;    // the other one has nothing to say yet
    int8_t last_number;  // of the last good packet
    bool ended;
    uint8_t message[4 + ATT_MTU];
    uint32_t have, want;
} link;

// ---- Radio ---------------------------------------------------------------------------------------

static bool reached(uint32_t time) {
    return (int32_t)(cyw_cycles() - time) >= 0;
}

static void tune(uint32_t channel) {  // 0 to 36 data, 37 to 39 advertising
    uint32_t mhz = channel == 37   ? 2402
                   : channel == 38 ? 2426
                   : channel == 39 ? 2480
                   : channel < 11  ? 2404 + 2 * channel
                                   : 2406 + 2 * channel;
    REG32(BT_LE_CHANNEL) = 0x80 | (mhz - 2402);
    REG32(BT_LE_WHITEN_INDEX) = channel;
}

static void write_packet(uint32_t to, const uint8_t *from, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 4) {
        uint32_t w = 0;
        for (uint32_t k = i; k < i + 4 && k < bytes; k++)
            w |= (uint32_t)from[k] << 8 * (k - i);
        REG32(to + i) = w;
    }
}

static void read_packet(uint8_t *to, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 4) {
        uint32_t w = REG32(BT_LE_HEARD + i);
        for (uint32_t k = i; k < i + 4 && k < bytes; k++)
            to[k] = w >> 8 * (k - i);
    }
}

static void radio_stop(void) {  // otherwise it goes on listening on the old channel
    REG32(BT_LE_STOP) = 0x60000;
    REG32(BT_LE_START) = 0;
    REG32(BT_LE_STOP) = 0x260000;
}

// Waits for one of the radio events until `end`. Returns the events, 0 = none came. After HEADER,
// *header is the header of the packet and *at the time.
static uint32_t radio_event(uint32_t end, uint32_t *at, uint32_t *header) {
    const uint32_t all =
        BT_RADIO_EVENTS_DONE_M | BT_RADIO_EVENTS_HEADER_M | BT_RADIO_EVENTS_SENT_M;
    while (!reached(end)) {
        uint32_t events = REG32(BT_RADIO_EVENTS) & all;
        if (!events)
            continue;
        uint32_t now = cyw_cycles();
        REG32(BT_RADIO_EVENTS) = events;
        if (events & BT_RADIO_EVENTS_HEADER_M) {
            *at = now;
            cyw_wait_us(10);  // the length comes last
            *header = REG32(BT_LE_HEADER_NOW) & 0xffff;
        }
        return events;
    }
    return 0;
}

// Receives one packet that starts before `end`
static bool receive(uint32_t end, uint32_t *at, uint32_t *header) {
    uint32_t events = 0;
    while (!(events & BT_RADIO_EVENTS_HEADER_M)) {
        events = radio_event(end + US(HEADER_US + 20), at, header);
        if (!events)
            return false;
    }
    if (!(events & BT_RADIO_EVENTS_DONE_M))
        events = radio_event(*at + US(400), at, header);
    return events & BT_RADIO_EVENTS_DONE_M && REG32(BT_LE_RESULT) & BT_LE_RESULT_GOOD_M;
}

// ---- Connection: packets to send -----------------------------------------------------------------

static void send(uint8_t kind, const void *data, uint32_t bytes) {
    if (link.in - link.out == 4)
        return;  // the phone asks one thing at a time, so this does not happen
    packet_t *p = &link.queue[link.in++ % 4];
    p->kind = kind, p->bytes = bytes;
    memcpy(p->data, data, bytes);
}

static void fill_slot(uint32_t slot, const packet_t *p) {
    uint32_t header = p->kind | slot << 3 | p->bytes << 8, was = REG32(BT_LE_HEADER);
    write_packet(slot ? BT_LE_SEND_2 : BT_LE_SEND, p->data, p->bytes);
    REG32(BT_LE_HEADER) = slot ? (was & 0xffff) | header << 16 : (was & 0xffff0000) | header;
}

static void fill_other_slot(void) {
    if (!link.other_empty || link.in == link.out)
        return;
    fill_slot(!link.slot, &link.queue[link.out++ % 4]);
    link.other_empty = false;
}

// ---- Connection: received packets ----------------------------------------------------------------

static uint32_t get16(const uint8_t *p) {
    return p[0] | p[1] << 8;
}

static bool map_ok(const uint8_t map[5]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < 37; i++)
        n += map[i / 8] >> i % 8 & 1;
    return n >= 2;
}

static void set_map(const uint8_t map[5]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < 37; i++)
        if (map[i / 8] >> i % 8 & 1)
            link.used[n++] = i;
    memcpy(link.map, map, 5);
    link.count = n;
}

static uint32_t channel(void) {  // for this event, from link.unmapped
    uint32_t u = link.unmapped;
    return link.map[u / 8] >> u % 8 & 1 ? u : link.used[u % link.count];
}

// t: window size (1 byte), window offset, interval, latency, timeout (2 bytes each)
static bool timing_ok(const uint8_t *t) {
    uint32_t size = t[0], offset = get16(t + 1), interval = get16(t + 3), timeout = get16(t + 7);
    return interval >= 6 && interval <= 3200 && timeout >= 10 && timeout <= 3200 && size >= 1 &&
           size <= 8 && size < interval && offset <= interval;
}

static void control(const uint8_t *d, uint32_t bytes) {
    enum {
        UPDATE = 0x00, CHANNEL_MAP = 0x01, TERMINATE = 0x02, ENCRYPT = 0x03, UNKNOWN = 0x07,
        FEATURES = 0x08, FEATURES_ANSWER = 0x09, VERSION = 0x0c, REJECT = 0x0d,
        REJECT_EXTENDED = 0x11, PING = 0x12, PING_ANSWER = 0x13,
    };
    uint8_t answer[9] = {0};
    switch (d[0]) {
    case UPDATE:
        if (bytes < 12 || !timing_ok(d + 1)) {
            link.ended = true;
            return;
        }
        memcpy(link.timing, d + 1, 11);
        link.timing_at = get16(d + 10), link.new_timing = true;
        return;
    case CHANNEL_MAP:
        if (bytes < 8 || !map_ok(d + 1)) {
            link.ended = true;
            return;
        }
        memcpy(link.map_next, d + 1, 5);
        link.map_at = get16(d + 6), link.new_map = true;
        return;
    case TERMINATE:
        link.ended = true;
        return;
    case ENCRYPT:
        answer[0] = REJECT, answer[1] = 0x1a;  // not supported
        send(CONTROL_PDU, answer, 2);
        return;
    case FEATURES:
        answer[0] = FEATURES_ANSWER;  // none
        send(CONTROL_PDU, answer, 9);
        return;
    case VERSION:
        answer[0] = VERSION, answer[1] = 8;  // Bluetooth 4.2
        answer[2] = answer[3] = 0xff;        // no company
        send(CONTROL_PDU, answer, 6);
        return;
    case PING:
        answer[0] = PING_ANSWER;
        send(CONTROL_PDU, answer, 1);
        return;
    case UNKNOWN:
    case FEATURES_ANSWER:
    case REJECT:
    case REJECT_EXTENDED:
    case PING_ANSWER:
        return;
    }
    answer[0] = UNKNOWN, answer[1] = d[0];
    send(CONTROL_PDU, answer, 2);
}

static void data(uint32_t kind, const uint8_t *d, uint32_t bytes) {  // L2CAP
    enum { ATT = 4, SIGNALS = 5, SECURITY = 6 };
    if (kind == FIRST) {
        link.have = 0;
        link.want = bytes >= 4 ? 4 + get16(d) : 0;
        if (link.want > sizeof link.message)
            link.want = 0;
    }
    if (!link.want || link.have + bytes > link.want) {
        link.want = 0;
        return;
    }
    memcpy(link.message + link.have, d, bytes);
    link.have += bytes;
    if (link.have < link.want)
        return;
    const uint8_t *m = link.message + 4;
    uint32_t to = get16(link.message + 2), n = link.want - 4, size = 0;
    uint8_t answer[4 + ATT_MTU] = {0}, *a = answer + 4;
    link.want = 0;
    if (!n)
        return;
    if (to == ATT) {
        size = att_request(m, n, a);
    } else if (to == SECURITY && m[0] == 1) {  // pairing: not supported
        a[0] = 5, a[1] = 5, size = 2;
    } else if (to == SIGNALS && n >= 2 && !(m[0] & 1)) {  // a request: not understood
        a[0] = 1, a[1] = m[1], a[2] = 2, size = 6;
    }
    if (!size)
        return;
    answer[0] = size, answer[2] = to;
    send(FIRST, answer, 4 + size);
}

// ---- Connection: events --------------------------------------------------------------------------

static void disconnect(void) {
    radio_stop();
    link.on = false;
    shared->connected = 0;
    advertise_at = cyw_cycles();
}

// `d` is the part of the request after the two addresses, `end` the time when it ended
static void connect(const uint8_t *d, uint32_t end) {
    static const uint16_t accuracy[] = {500, 250, 150, 100, 75, 50, 30, 20};
    memset(&link, 0, sizeof link);
    link.interval = get16(d + 10), link.timeout = get16(d + 14);
    link.hop = d[21] & 31, link.ppm = accuracy[d[21] >> 5] + 50;
    if (!map_ok(d + 16) || !timing_ok(d + 7))
        return;
    set_map(d + 16);
    link.unmapped = link.hop;
    link.width = d[7] * UNIT;
    link.next = end + (1 + get16(d + 8)) * UNIT;
    link.last = end;
    link.last_number = -1;
    radio_stop();
    REG32(BT_LE_CLOCK) &= ~BT_LE_CLOCK_SEND_M;
    REG32(BT_LE_CONTROL) = CONTROL_ANSWER;
    REG32(BT_LE_ACCESS_ADDRESS) = get16(d) | get16(d + 2) << 16;
    REG32(BT_LE_CRC_START) = get16(d + 4) | d[6] << 16;
    REG32(BT_LE_LISTEN_TIME) = ~0u;
    fill_slot(0, &empty);
    fill_slot(1, &empty);
    link.other_empty = true;
    link.on = true;
    shared->connections++;
}

// Changes announced by the phone start at an event with a given number
static void apply_changes(void) {
    uint16_t now = link.event;
    if (link.new_map && now == link.map_at) {
        link.new_map = false;
        set_map(link.map_next);
    }
    if (link.new_timing && now == link.timing_at) {
        link.new_timing = false;
        link.next += get16(link.timing + 1) * UNIT;
        link.width += link.timing[0] * UNIT;
        link.interval = get16(link.timing + 3), link.timeout = get16(link.timing + 7);
    }
}

static uint32_t uncertainty(void) {  // of the time of the next packet
    uint32_t us = (link.next - link.last) / US(1), most = link.interval * 1250 / 4;
    uint32_t wrong = 40 + us / 1000 * link.ppm / 1000;
    return US(wrong < most ? wrong : most);
}

static void connection_event(void) {
    uint32_t at = 0, header = 0, around = uncertainty();
    tune(channel());
    REG32(BT_RADIO_EVENTS) = 7;
    REG32(BT_LE_START) = START_LISTEN;
    bool good = receive(link.next + link.width + around, &at, &header);
    uint8_t d[32];
    uint32_t kind = header & 3, bytes = header >> 8 & 31;
    bool fresh = false;
    if (good) {
        uint8_t number = header >> 3 & 1, wanted = header >> 2 & 1;
        fresh = number != link.last_number;
        link.last_number = number;
        if (fresh)
            read_packet(d, bytes);
        uint32_t unused;
        radio_event(cyw_cycles() + US(700), &unused, &unused);  // the hardware answers
        if (wanted != link.slot) {  // the packet before is acknowledged, now the other one was sent
            link.slot = wanted;
            fill_slot(!link.slot, &empty);
            link.other_empty = true;
        }
        link.last = link.next = at - US(HEADER_US);
        link.width = 0;
        link.established = true;
        shared->connected = 1;
    }
    radio_stop();
    shared->events++;
    shared->missed += !good;
    link.missed = good ? 0 : link.missed + 1;
    if (fresh && bytes) {
        if (kind == CONTROL_PDU)
            control(d, bytes);
        else if (kind)
            data(kind, d, bytes);
    }
    fill_other_slot();
    if (link.ended || cyw_cycles() - link.last > link.timeout * US(10000) ||
        (!link.established && link.missed == 6)) {
        disconnect();
        return;
    }
    link.event++;
    link.next += link.interval * UNIT;
    link.unmapped = (link.unmapped + link.hop) % 37;
    apply_changes();
}

// ---- Advertising ---------------------------------------------------------------------------------

// Sends one advertisement and waits shortly for a request to connect
static void advertise(uint32_t on_channel) {
    uint8_t d[37] = {0}, address[8];
    uint32_t n = 0, at = 0, header = 0;
    uint32_t words[2] = {shared->address[0], shared->address[1]};
    memcpy(address, words, 8);
    memcpy(d, address, 6);
    d[6] = 2, d[7] = 1, d[8] = 6;  // flags: visible to everybody, LE only
    while (n < BLE_NAME && shared->name[n]) {
        d[11 + n] = shared->name[n];
        n++;
    }
    d[9] = n + 1, d[10] = 9;  // the name

    REG32(BT_LE_CLOCK) |= BT_LE_CLOCK_SEND_M;
    REG32(BT_LE_CONTROL) = CONTROL_SEND;
    REG32(BT_LE_ACCESS_ADDRESS) = ADVERTISING_ADDRESS;
    REG32(BT_LE_CRC_START) = ADVERTISING_CRC;
    REG32(BT_LE_LISTEN_TIME) = listen_time;
    tune(on_channel);
    write_packet(BT_LE_SEND, d, 11 + n);
    REG32(BT_LE_HEADER) = ADV_IND | RANDOM_ADDRESS | (11 + n) << 8;
    REG32(BT_RADIO_EVENTS) = 7;
    REG32(BT_LE_START) = START_SEND;
    bool sent = radio_event(cyw_cycles() + US(3000), &at, &header) & BT_RADIO_EVENTS_SENT_M;
    bool good = sent && receive(cyw_cycles() + US(200), &at, &header);
    uint32_t end = cyw_cycles() - US(4);
    radio_stop();
    if (!good || (header & 15) != CONNECT_IND || (header >> 8 & 63) != 34)
        return;
    read_packet(d, 34);
    if (!memcmp(d + 6, address, 6))
        connect(d + 12, end);
}

// ---- Program -------------------------------------------------------------------------------------

// where: address of ble_shared_t in the RAM of the Wi-Fi CPU
CYW_CALL(void, start, uint32_t where) {
    REG32(BT_RADIO_WAKE) |= 0x200;
    cyw_wait_ms(5);
    listen_time = REG32(BT_LE_LISTEN_TIME);
    shared = CYW_WIFI_RAM(where);
}

void cyw_loop(void) {
    if (!shared)
        return;
    if (link.on) {
        if (reached(link.next - uncertainty() - US(LEAD_US)))
            connection_event();
    } else if (reached(advertise_at)) {
        for (uint32_t c = 37; c < 40 && !link.on; c++)
            advertise(c);
        advertise_at = cyw_cycles() + US(50000) + (cyw_bt_random() & 0x3ffff);  // plus 0 to 5.5 ms
    }
}
