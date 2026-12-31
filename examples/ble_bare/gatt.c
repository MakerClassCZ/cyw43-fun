// The services of the device: edit the table below to make your own. See gatt.h
#include <stdbool.h>
#include <string.h>
#include "gatt.h"

volatile ble_shared_t *shared;

// ---- Values --------------------------------------------------------------------------------------

static uint32_t read_name(uint8_t *to) {
    uint32_t n = 0;
    while (n < BLE_NAME && shared->name[n]) {
        to[n] = shared->name[n];
        n++;
    }
    return n;
}

static uint32_t read_temperature(uint8_t *to) {  // the standard format: hundredths of a degree
    int t = shared->temperature * 100;
    to[0] = t, to[1] = t >> 8;
    return 2;
}

static uint32_t read_led(uint8_t *to) {
    to[0] = shared->led;
    return 1;
}

static bool write_led(const uint8_t *from, uint32_t bytes) {
    if (bytes != 1 || from[0] > 1)
        return false;
    shared->led = from[0];
    return true;
}

// ---- Table ---------------------------------------------------------------------------------------

// Our own 128-bit UUIDs, e5b1NNNN-5be0-4c31-8f4b-2d7e519a4343, the lowest byte first. Generate
// others for your device.
#define UUID(n)                                                                                    \
    0x43, 0x43, 0x9a, 0x51, 0x7e, 0x2d, 0x4b, 0x8f, 0x31, 0x4c, 0xe0, 0x5b, (n) & 0xff, (n) >> 8,  \
        0xb1, 0xe5
#define UUID16(n) (n) & 0xff, (n) >> 8
#define BYTES(...)                                                                                 \
    .data = (const uint8_t[]){__VA_ARGS__}, .bytes = sizeof((const uint8_t[]){__VA_ARGS__})

enum { SERVICE = 0x2800, CHARACTERISTIC = 0x2803, DESCRIPTION = 0x2901 };
enum { READ = 0x02, WRITE_COMMAND = 0x04, WRITE = 0x08 };

static const uint8_t led_uuid[16] = {UUID(2)};

typedef struct {
    uint16_t type;                                         // UUID, 0 = uuid[16]
    const uint8_t *uuid;
    const uint8_t *data;                                   // a constant value,
    uint32_t bytes;
    uint32_t (*read)(uint8_t *to);                         // or up to 32 bytes from a function
    bool (*write)(const uint8_t *from, uint32_t bytes);  // false = not a valid value
} attribute_t;

// The handle of a line is its number, from 1. A characteristic is its declaration {properties,
// handle of the value, UUID of the value} and the value itself.
static const attribute_t table[] = {
    /*  1 */ {SERVICE, BYTES(UUID16(0x1800))},  // Generic Access
    /*  2 */ {CHARACTERISTIC, BYTES(READ, UUID16(3), UUID16(0x2a00))},
    /*  3 */ {0x2a00, .read = read_name},
    /*  4 */ {CHARACTERISTIC, BYTES(READ, UUID16(5), UUID16(0x2a01))},
    /*  5 */ {0x2a01, BYTES(UUID16(0))},        // appearance: unknown
    /*  6 */ {SERVICE, BYTES(UUID16(0x1801))},  // Generic Attribute
    /*  7 */ {SERVICE, BYTES(UUID16(0x181a))},  // Environmental Sensing
    /*  8 */ {CHARACTERISTIC, BYTES(READ, UUID16(9), UUID16(0x2a6e))},
    /*  9 */ {0x2a6e, .read = read_temperature},
    /* 10 */ {SERVICE, BYTES(UUID(1))},         // our own
    /* 11 */ {CHARACTERISTIC, BYTES(READ | WRITE | WRITE_COMMAND, UUID16(12), UUID(2))},
    /* 12 */ {0, led_uuid, .read = read_led, .write = write_led},
    /* 13 */ {DESCRIPTION, BYTES('L', 'E', 'D')},
};
enum { COUNT = sizeof table / sizeof *table };

// ---- Attribute protocol --------------------------------------------------------------------------

enum {
    ERROR = 0x01, MTU = 0x02, FIND_INFORMATION = 0x04, FIND_BY_VALUE = 0x06, READ_BY_TYPE = 0x08,
    READ_VALUE = 0x0a, READ_BLOB = 0x0c, READ_BY_GROUP = 0x10, WRITE_VALUE = 0x12, CONFIRM = 0x1e,
    WRITE_NO_ANSWER = 0x52,  // the answer to a request is its number + 1
};
enum {
    BAD_HANDLE = 0x01, NOT_WRITABLE = 0x03, BAD_REQUEST = 0x04,
    NOT_SUPPORTED = 0x06, BAD_OFFSET = 0x07, NOT_FOUND = 0x0a, BAD_GROUP = 0x10, BAD_VALUE = 0x80,
};

static uint32_t get16(const uint8_t *p) {
    return p[0] | p[1] << 8;
}

static uint8_t *put16(uint8_t *p, uint32_t v) {
    p[0] = v, p[1] = v >> 8;
    return p + 2;
}

static uint32_t error(uint8_t *answer, uint8_t request, uint32_t handle, uint8_t why) {
    answer[0] = ERROR, answer[1] = request;
    put16(answer + 2, handle);
    answer[4] = why;
    return 5;
}

static uint32_t value(const attribute_t *a, uint8_t to[32]) {
    if (a->read)
        return a->read(to);
    memcpy(to, a->data, a->bytes);
    return a->bytes;
}

static bool is_type(const attribute_t *a, const uint8_t *uuid, uint32_t bytes) {
    if (bytes == 2)
        return a->type && a->type == get16(uuid);
    return bytes == 16 && !a->type && !memcmp(a->uuid, uuid, 16);
}

static uint32_t group_end(uint32_t handle) {  // the last handle of the service that starts here
    while (handle < COUNT && table[handle].type != SERVICE)
        handle++;
    return handle;
}

static uint32_t find_information(uint32_t from, uint32_t to, uint8_t *answer) {
    uint8_t *p = answer + 2;
    uint32_t size = 0;
    for (uint32_t h = from; h <= to && h <= COUNT; h++) {
        const attribute_t *a = &table[h - 1];
        uint32_t n = a->type ? 2 : 16;
        if ((size && n != size) || p + 2 + n > answer + ATT_MTU)
            break;
        size = n;
        p = put16(p, h);
        if (a->type)
            put16(p, a->type);
        else
            memcpy(p, a->uuid, 16);
        p += n;
    }
    answer[1] = size == 2 ? 1 : 2;
    return size ? p - answer : 0;
}

static uint32_t read_by_type(uint32_t from, uint32_t to, const uint8_t *uuid, uint32_t uuid_bytes,
                             bool group, uint8_t *answer) {
    uint8_t *p = answer + 2, v[32];
    uint32_t size = 0, head = group ? 4 : 2;
    for (uint32_t h = from; h <= to && h <= COUNT; h++) {
        const attribute_t *a = &table[h - 1];
        if (!is_type(a, uuid, uuid_bytes))
            continue;
        uint32_t n = value(a, v);
        if (n > ATT_MTU - 2 - head)
            n = ATT_MTU - 2 - head;
        if ((size && head + n != size) || p + head + n > answer + ATT_MTU)
            break;
        size = head + n;
        p = put16(p, h);
        if (group)
            p = put16(p, group_end(h));
        memcpy(p, v, n);
        p += n;
    }
    answer[1] = size;
    return size ? p - answer : 0;
}

static uint32_t find_by_value(uint32_t from, uint32_t to, const uint8_t *type, const uint8_t *wanted,
                              uint32_t bytes, uint8_t *answer) {
    uint8_t *p = answer + 1, v[32];
    for (uint32_t h = from; h <= to && h <= COUNT && p + 4 <= answer + ATT_MTU; h++) {
        const attribute_t *a = &table[h - 1];
        if (!is_type(a, type, 2) || value(a, v) != bytes || memcmp(v, wanted, bytes))
            continue;
        p = put16(p, h);
        p = put16(p, a->type == SERVICE ? group_end(h) : h);
    }
    return p > answer + 1 ? p - answer : 0;
}

uint32_t att_request(const uint8_t *q, uint32_t n, uint8_t *answer) {
    static const uint8_t least[] = {  // bytes of a request; others are not supported
        [MTU] = 3,       [FIND_INFORMATION] = 5, [FIND_BY_VALUE] = 7, [READ_BY_TYPE] = 7,
        [READ_VALUE] = 3, [READ_BLOB] = 5,       [READ_BY_GROUP] = 7, [WRITE_VALUE] = 3,
    };
    uint8_t what = q[0];
    if (what == WRITE_NO_ANSWER) {
        uint32_t h = n >= 3 ? get16(q + 1) : 0;
        if (h && h <= COUNT && table[h - 1].write)
            table[h - 1].write(q + 3, n - 3);
        return 0;
    }
    if (what & 0x40 || what == CONFIRM)
        return 0;
    if (what >= sizeof least || !least[what])
        return error(answer, what, 0, NOT_SUPPORTED);
    if (n < least[what])
        return error(answer, what, 0, BAD_REQUEST);
    if (what == MTU) {
        answer[0] = MTU + 1;
        put16(answer + 1, ATT_MTU);
        return 3;
    }

    uint32_t handle = get16(q + 1), size = 0;
    if (what == READ_VALUE || what == READ_BLOB || what == WRITE_VALUE) {
        if (!handle || handle > COUNT)
            return error(answer, what, handle, BAD_HANDLE);
        const attribute_t *a = &table[handle - 1];
        if (what == WRITE_VALUE) {
            if (!a->write)
                return error(answer, what, handle, NOT_WRITABLE);
            if (!a->write(q + 3, n - 3))
                return error(answer, what, handle, BAD_VALUE);
            size = 1;
        } else {
            uint8_t v[32];
            uint32_t at = what == READ_BLOB ? get16(q + 3) : 0, bytes = value(a, v);
            if (at > bytes)
                return error(answer, what, handle, BAD_OFFSET);
            size = bytes - at < ATT_MTU - 1 ? bytes - at : ATT_MTU - 1;
            memcpy(answer + 1, v + at, size);
            size++;
        }
    } else {
        uint32_t end = get16(q + 3);
        if (!handle || handle > end)
            return error(answer, what, handle, BAD_HANDLE);
        if (what == READ_BY_GROUP && !(n == 7 && get16(q + 5) == SERVICE))
            return error(answer, what, handle, BAD_GROUP);
        if (what == FIND_INFORMATION)
            size = find_information(handle, end, answer);
        else if (what == FIND_BY_VALUE)
            size = find_by_value(handle, end, q + 5, q + 7, n - 7, answer);
        else
            size = read_by_type(handle, end, q + 5, n - 5, what == READ_BY_GROUP, answer);
        if (!size)
            return error(answer, what, handle, NOT_FOUND);
    }
    answer[0] = what + 1;
    return size;
}
