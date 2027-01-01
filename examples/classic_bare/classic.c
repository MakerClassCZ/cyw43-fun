// Classic Bluetooth (BR) link controller of a peripheral: answers searches, accepts one connection
// and passes its messages to proto.c. Runs on the Bluetooth CPU without the vendor firmware.
// The hardware answers an inquiry and a page by itself, hops, and checks and makes the packet
// checksums. The program starts the scan windows, acknowledges packets and prepares the answers.
#include <string.h>
#include "cyw_chip.h"
#include "proto.h"

enum {
    INQUIRY_SCAN = 0x800600,
    PAGE_SCAN = 0x800300,
    CONNECTION = 0x800100,
    HOP_INQUIRY_SCAN = 0x64,
    HOP_PAGE_SCAN = 0x24,
    HOP_CONNECTION = 0x25,
    WINDOW_US = 11250,
    GENERAL_INQUIRY = 0x9e8b33,  // the address part every search uses
    LOST_MS = 2000,              // the connection ends after this long without a packet
    FIRST_MS = 100,              // or if the first one does not come
};
enum { TYPE_NULL = 0, TYPE_FHS = 2, TYPE_DM1 = 3, TYPE_DH1 = 4 };  // packets
enum { LLID_LMP = 3, LLID_START = 2, LLID_MORE = 1 };  // data: LMP, start or rest of an L2CAP frame

// ---- Hardware ------------------------------------------------------------------------------------

static void reset(void) {  // stops the state machine
    REG32(BT_BR_COMMAND) |= 0x80000000;
    cyw_wait_us(2);
    REG32(BT_BR_COMMAND) &= ~0x80000000;
    REG32(BT_BR_COMMAND) = 0;
}

static void command(uint32_t what, uint32_t hop) {
    reset();
    REG32(BT_BR_HOP) = hop;
    REG32(BT_BR_STATUS) = 7;
    REG32(BT_RADIO_EVENTS) = 7;
    REG32(BT_BR_PICONET) = 1;
    REG32(BT_BR_COMMAND) = what;
}

// The sync word that starts every packet to or from an address: the (64,30) code of the Bluetooth
// specification. Bit i is the i-th bit on air.
static uint64_t sync_word(uint32_t lap) {
    const uint64_t noise = 0x83848D96BBCC54FCull, generator = 0x585713DA9ull;
    uint64_t data = (lap | (uint64_t)(lap >> 23 ? 0x13 : 0x2c) << 24) ^ noise >> 34;
    uint64_t rest = data << 34;
    for (int i = 63; i >= 34; i--)
        if (rest >> i & 1)
            rest ^= generator << (i - 34);
    return (rest | data << 34) ^ noise;
}

static void write_packet(const uint8_t *data, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 4) {
        uint32_t word = 0;
        memcpy(&word, data + i, bytes - i < 4 ? bytes - i : 4);
        REG32(BT_BR_SEND + i) = word;
    }
}

// The packet that follows the answer to a search: the name, so that the list shows it at once
static void more_about_us(void) {
    uint8_t data[PROTO_MOST] = {0};
    uint32_t n = 0;
    while (n < PROTO_MOST - 2 && shared->name[n]) {
        data[2 + n] = shared->name[n];
        n++;
    }
    data[0] = n + 1;
    data[1] = shared->name[n] ? 8 : 9;  // a part of the name or all of it
    write_packet(data, PROTO_MOST);
    REG32(BT_BR_SEND_LENGTH) = LLID_START | PROTO_MOST << 3;
    REG32(BT_BR_SEND_HEADER) = 0xc00 | TYPE_DM1 << 3;
}

// One scan window. Returns true if the hardware answered somebody.
static bool scan(uint32_t what) {
    bool answered = false;
    uint32_t start = cyw_time_us(), sent = 0, answer_at = 0;
    REG32(BT_BR_SCAN_PHASE) = REG32(BT_BR_CLOCK) >> 12 & 31;
    command(what, what == INQUIRY_SCAN ? HOP_INQUIRY_SCAN : HOP_PAGE_SCAN);
    while (cyw_time_us() - start < 2 * WINDOW_US) {
        uint32_t status = REG32(BT_BR_STATUS);
        if (status & BT_BR_STATUS_ANSWERING_M && !answered) {
            answered = true;
            answer_at = cyw_time_us();
        }
        if (what == INQUIRY_SCAN && answered) {  // the answer, then the name: see BR_INQUIRY_ANSWER
            uint32_t events = REG32(BT_RADIO_EVENTS) & 7;
            REG32(BT_RADIO_EVENTS) = events;
            if (events & BT_RADIO_EVENTS_SENT_M && !sent++)
                more_about_us();
            if (sent == 2 || cyw_time_us() - answer_at > 4000)
                break;
        } else if (!(status & BT_BR_STATUS_ANSWERING_M) && (answered || status & BT_BR_STATUS_DONE_M)) {
            break;
        }
    }
    return answered;
}

// ---- Connection ----------------------------------------------------------------------------------

static struct {
    uint8_t bytes, llid, data[PROTO_MOST];
} queue[8];  // packets to send
static uint32_t queue_in, queue_out;
static uint8_t frame[L2CAP_MOST];  // the L2CAP frame that is arriving
static uint32_t frame_have, frame_want;

// Queues an answer, in as many packets as it needs
static void send(uint32_t llid, const uint8_t *data, uint32_t bytes) {
    if (!bytes || queue_in - queue_out + (bytes + PROTO_MOST - 1) / PROTO_MOST > 8)
        return;  // the other side asks again
    for (uint32_t i = 0; i < bytes; i += PROTO_MOST) {
        uint32_t part = bytes - i < PROTO_MOST ? bytes - i : PROTO_MOST;
        queue[queue_in % 8].bytes = part, queue[queue_in % 8].llid = i ? LLID_MORE : llid;
        memcpy(queue[queue_in % 8].data, data + i, part);
        queue_in++;
    }
}

// A packet of an L2CAP frame: answers when the frame is whole
static void l2cap_packet(uint32_t llid, const uint8_t *data, uint32_t bytes) {
    if (llid == LLID_START) {
        frame_have = 0;
        frame_want = bytes >= 2 ? 4 + (data[0] | data[1] << 8) : 0;
        if (frame_want > L2CAP_MOST)
            frame_want = 0;
    }
    if (!frame_want || frame_have + bytes > frame_want) {
        frame_want = 0;
        return;
    }
    memcpy(frame + frame_have, data, bytes);
    frame_have += bytes;
    if (frame_have < frame_want)
        return;
    uint8_t answer[L2CAP_MOST];
    frame_want = 0;
    send(LLID_START, answer, l2cap_request(frame, frame_have, answer));
}

static uint32_t send_header(bool data, uint32_t sequence, uint32_t acknowledge, uint32_t address) {
    return (data ? 0xc00 | TYPE_DM1 << 3 : TYPE_NULL << 3) | sequence << 9 | acknowledge << 8 | 0x80 |
           address;
}

// fhs: the packet with which the central introduced itself
static void connection(const uint32_t fhs[5]) {
    uint32_t address = fhs[3] >> 16 & 7;  // our number in the piconet
    uint32_t sequence = 1, acknowledge = 0, last_sequence = 2;
    bool loaded = false, on_air = false, first = true, end = false;
    uint32_t heard = cyw_time_ms();
    queue_in = queue_out = frame_want = 0;

    REG32(BT_BR_SELECT) = 1;
    REG32(BT_BR_PEER_UAP) = fhs[2] & 0xff;
    REG32(BT_BR_PEER_SYNC) = fhs[0];
    REG32(BT_BR_PEER_SYNC + 4) = fhs[1] & 0x3ffffff;
    REG32(BT_BR_SEND_HEADER) = TYPE_NULL << 3 | address;
    command(CONNECTION, HOP_CONNECTION);  // the clock of the central is already set, see BR_CLOCK_OFFSET

    while (!end && cyw_time_ms() - heard < (first ? FIRST_MS : LOST_MS)) {
        uint32_t events = REG32(BT_RADIO_EVENTS) & 7;
        if (!events)
            continue;
        REG32(BT_RADIO_EVENTS) = events;
        if (events & BT_RADIO_EVENTS_SENT_M)
            on_air = loaded;
        if (events & BT_RADIO_EVENTS_HEADER_M && !(events & BT_RADIO_EVENTS_DONE_M)) {
            acknowledge = 0;  // a packet is coming: not acknowledged until its checksum is right
            REG32(BT_BR_SEND_HEADER) = send_header(loaded, sequence, 0, address);
        }
        if (!(events & BT_RADIO_EVENTS_DONE_M))
            continue;
        uint32_t result = REG32(BT_BR_RESULT), header = REG32(BT_BR_HEADER);
        if (result & BT_BR_RESULT_HEADER_BAD_M || !(result & BT_BR_RESULT_HEADER_M) ||
            !(header & BT_BR_HEADER_GOOD_M) || (header & 7) != address)
            continue;
        if (first) {
            first = false;
            shared->connected = 1;
            shared->connections++;
        }
        heard = cyw_time_ms();
        shared->packets++;
        uint32_t type = header >> 3 & 15;
        if (on_air && header >> 8 & 1) {  // our packet arrived
            queue_out++;
            sequence ^= 1;
            loaded = on_air = false;
        }
        if (type == TYPE_DM1 || type == TYPE_DH1) {
            uint32_t length = (result & BT_BR_RESULT_LENGTH_M) >> BT_BR_RESULT_LENGTH_S;
            uint32_t bytes = length >> 3, llid = length & 3;
            uint8_t data[32], answer[PROTO_MOST];
            bool room = 8 - (queue_in - queue_out) >= (L2CAP_MOST + PROTO_MOST - 1) / PROTO_MOST;
            acknowledge = result & BT_BR_RESULT_GOOD_M && room;  // without room for an answer: send it again
            REG32(BT_BR_SEND_HEADER) = send_header(loaded, sequence, acknowledge, address);  // at once
            if (!(result & BT_BR_RESULT_GOOD_M)) {
                shared->bad++;
            } else if (room && (header >> 9 & 1) != last_sequence) {  // not a repetition
                last_sequence = header >> 9 & 1;
                for (uint32_t i = 0; i < bytes; i += 4) {
                    uint32_t word = REG32(BT_BR_HEARD + i);
                    memcpy(data + i, &word, 4);
                }
                if (llid == LLID_LMP)
                    send(LLID_LMP, answer, lmp_request(data, bytes, answer, &end));
                else if (llid)
                    l2cap_packet(llid, data, bytes);
            }
        }
        if (!loaded && queue_in != queue_out) {
            const uint8_t *data = queue[queue_out % 8].data;
            uint32_t bytes = queue[queue_out % 8].bytes;
            write_packet(data, bytes);
            REG32(BT_BR_SEND_LENGTH) = queue[queue_out % 8].llid | 4 | bytes << 3;
            loaded = true;
        }
        REG32(BT_BR_SEND_HEADER) = send_header(loaded, sequence, acknowledge, address);
    }
    reset();
    shared->connected = 0;
}

// ---- Program -------------------------------------------------------------------------------------

// where: address of classic_shared_t in the RAM of the Wi-Fi CPU
CYW_CALL(void, start, uint32_t where) {
    volatile classic_shared_t *s = CYW_WIFI_RAM(where);
    REG32(BT_RADIO_WAKE) |= 0x200;
    cyw_wait_ms(5);
    uint64_t own = sync_word(s->address[0] & 0xffffff), inquiry = sync_word(GENERAL_INQUIRY);
    REG32(BT_BR_OWN_SYNC) = (uint32_t)own;
    REG32(BT_BR_OWN_SYNC + 4) = own >> 32 & 3;
    REG32(BT_BR_ADDRESS) = s->address[0];
    REG32(BT_BR_ADDRESS + 4) = s->address[1] & 0xffff;
    REG32(BT_BR_CLASS) = s->device_class;
    REG32(BT_BR_INQUIRY_SYNC) = (uint32_t)inquiry;
    REG32(BT_BR_INQUIRY_SYNC + 4) = inquiry >> 32 & 0x3ffffff;
    REG32(BT_BR_FHS_HEADER) = 0x290;
    REG32(BT_BR_INQUIRY_ANSWER) = BT_BR_INQUIRY_ANSWER_MORE_M;
    REG32(BT_BR_PACKET_TABLE) = 1;  // basic rate
    REG32(BT_BR_WINDOW) = WINDOW_US;
    shared = s;
}

void cyw_loop(void) {
    static uint32_t quiet_until;  // after an answer to a search: a random pause, so that devices do not collide
    if (!shared)
        return;
    if ((int32_t)(cyw_time_ms() - quiet_until) >= 0 && scan(INQUIRY_SCAN)) {
        shared->found++;
        quiet_until = cyw_time_ms() + cyw_bt_random() % 640;
    }
    if (!scan(PAGE_SCAN))
        return;
    uint32_t fhs[5];
    for (int i = 0; i < 5; i++)
        fhs[i] = REG32(BT_BR_HEARD + 4 * i);
    bool whole = REG32(BT_BR_RESULT) & BT_BR_RESULT_GOOD_M && (REG32(BT_BR_HEADER) >> 3 & 15) == TYPE_FHS;
    if (whole)
        connection(fhs);
}
