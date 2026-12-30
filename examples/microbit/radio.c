// The radio of the BBC micro:bit, in the Wi-Fi CPU of the CYW43439 at 160 MHz.
//
// Frame, the lowest bit of a byte first: preamble 8 bits, address "tibu" and the group, length,
// version 1, group 0, protocol 1, data, CRC-16 with the top bit first. Everything after the group
// is whitened. There are no acknowledgements.
#include <string.h>
#include "gfsk1m.h"
#include "types.h"

enum {
    SYNC = 0x2e9646ae,  // "tibu" as on air
    CUT = 32,
};

CYW_QUEUE(microbit_frame_t, frames, 16);
CYW_SHARED(microbit_count_t, count);
CYW_SHARED(int32_t, group) = -1;  // receive only this group, -1 = all

static bool runs;
static uint32_t white, crc;

static uint32_t whiten(void) {
    uint32_t b = white & 1;
    white = white >> 1 ^ (b ? 0x44 : 0);
    return b;
}

static void crc_bit(uint32_t b) {
    crc = (crc << 1 & 0xffff) ^ ((crc >> 15 ^ b) & 1 ? 0x1021 : 0);
}

static void begin(uint32_t to) {  // the CRC includes the address
    crc = 0xffff, white = 0x58;
    for (int i = 31; i >= 0; i--)
        crc_bit(SYNC >> i & 1);
    for (int i = 0; i < 8; i++)
        crc_bit(to >> i & 1);
}

CYW_CALL(int, send, uint32_t to, const uint8_t data[MICROBIT_MAX], uint32_t length) {
    static uint8_t bits[8 * (1 + 5 + 4 + MICROBIT_MAX + 2)];
    uint32_t n = 0;
    if (length > MICROBIT_MAX)
        return CYW_E_RANGE;
    for (int i = 0; i < 8; i++)
        bits[n++] = i & 1;
    for (int i = 31; i >= 0; i--)
        bits[n++] = SYNC >> i & 1;
    for (int i = 0; i < 8; i++)
        bits[n++] = to >> i & 1;
    begin(to);
    const uint8_t head[4] = {length + 3, 1, 0, 1};
    for (uint32_t k = 0; k < 4 + length; k++)
        for (int i = 0; i < 8; i++) {
            uint32_t b = (k < 4 ? head[k] : data[k - 4]) >> i & 1;
            crc_bit(b);
            bits[n++] = b ^ whiten();
        }
    for (int i = 15; i >= 0; i--)
        bits[n++] = (crc >> i & 1) ^ whiten();
    count.late += gfsk_send(bits, n, cyw_cycles());
    count.sent++;
    return CYW_OK;
}

static int byte(void) {
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) {
        int b = gfsk_bit();
        if (b < 0)
            return -1;
        b ^= whiten();
        crc_bit(b);
        v |= b << i;
    }
    return v;
}

static void receive(void) {
    static microbit_frame_t f;
    uint32_t to = 0;
    f.ms = cyw_time_ms();
    f.dbm = cyw_radio_dbm(gfsk_strength);
    for (int i = 0; i < 8; i++)
        to |= (gfsk_bit() & 1) << i;
    if (group >= 0 && to != (uint32_t)group)
        return;
    f.group = to;
    begin(to);
    uint32_t length = byte();
    if (length < 3 || length > 3 + MICROBIT_MAX)
        return;
    for (uint32_t k = 0; k < length + 2; k++) {
        int v = byte();
        if (v < 0)
            return;
        if (k == 2)
            f.protocol = v;
        else if (k > 2 && k < length)
            f.data[k - 3] = v;
        // MakeCode asks for 35 bytes, but the radio of the micro:bit cuts the frame at 32
        if (length > CUT && k == CUT + 1 && !crc)
            length = CUT;
    }
    f.length = length - 3;
    if (crc) {
        count.bad++;
        return;
    }
    count.good++;
    cyw_push(frames, &f);
}

CYW_CALL(int, start, uint32_t channel, int dbm) {  // channel 0 to 83, 2400 MHz + it
    runs = false;
    int e = gfsk_start(2400 + channel, dbm, 167);
    runs = !e;
    return e;
}

void cyw_loop(void) {
    if (!runs)
        return;
    gfsk_look();
    if (gfsk_find(SYNC, 1000))
        receive();
}
