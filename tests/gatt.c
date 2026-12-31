// The attribute protocol of examples/ble_bare: what a phone does after it connects, and requests
// that make no sense
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gatt.h"

static uint8_t a[64];
static uint32_t n;

#define CHECK(x) ((x) ? (void)0 : (printf("line %d: %s\n", __LINE__, #x), exit(1)))
#define ASK(...)                                                                                   \
    (memset(a, 0xee, sizeof a),                                                                    \
     n = att_request((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}), a),   \
     CHECK(n <= ATT_MTU), CHECK(a[ATT_MTU] == 0xee))
#define ANSWER(...)                                                                                \
    CHECK(n == sizeof((const uint8_t[]){__VA_ARGS__}) &&                                           \
          !memcmp(a, (const uint8_t[]){__VA_ARGS__}, n))

int main(void) {
    static ble_shared_t s = {.name = "Pico BLE", .temperature = -5};
    shared = &s;
    ASK(0x02, 0xf7, 0x00);
    ANSWER(0x03, 23, 0);
    // services: three with a short UUID, then ours
    ASK(0x10, 1, 0, 0xff, 0xff, 0x00, 0x28);
    ANSWER(0x11, 6, 1, 0, 5, 0, 0x00, 0x18, 6, 0, 6, 0, 0x01, 0x18, 7, 0, 9, 0, 0x1a, 0x18);
    ASK(0x10, 10, 0, 0xff, 0xff, 0x00, 0x28);
    CHECK(n == 22 && a[1] == 20 && a[2] == 10 && a[4] == 13 && a[21] == 0xe5);
    ASK(0x10, 14, 0, 0xff, 0xff, 0x00, 0x28);
    ANSWER(0x01, 0x10, 14, 0, 0x0a);
    // characteristics
    ASK(0x08, 7, 0, 9, 0, 0x03, 0x28);
    ANSWER(0x09, 7, 8, 0, 0x02, 9, 0, 0x6e, 0x2a);
    ASK(0x08, 10, 0, 13, 0, 0x03, 0x28);
    CHECK(n == 23 && a[1] == 21 && a[4] == 0x0e && a[5] == 12);
    ASK(0x04, 13, 0, 13, 0);
    ANSWER(0x05, 1, 13, 0, 0x01, 0x29);
    ASK(0x04, 12, 0, 13, 0);
    CHECK(n == 20 && a[1] == 2 && a[2] == 12);
    ASK(0x06, 1, 0, 0xff, 0xff, 0x00, 0x28, 0x1a, 0x18);
    ANSWER(0x07, 7, 0, 9, 0);
    // values
    ASK(0x0a, 3, 0);
    ANSWER(0x0b, 'P', 'i', 'c', 'o', ' ', 'B', 'L', 'E');
    ASK(0x0c, 3, 0, 5, 0);
    ANSWER(0x0d, 'B', 'L', 'E');
    ASK(0x0c, 3, 0, 9, 0);
    ANSWER(0x01, 0x0c, 3, 0, 0x07);
    ASK(0x0a, 9, 0);
    ANSWER(0x0b, 0x0c, 0xfe);  // -5.00
    ASK(0x12, 12, 0, 1);
    ANSWER(0x13);
    CHECK(s.led == 1);
    ASK(0x0a, 12, 0);
    ANSWER(0x0b, 1);
    ASK(0x52, 12, 0, 0);
    CHECK(n == 0 && s.led == 0);
    ASK(0x12, 12, 0, 2);
    ANSWER(0x01, 0x12, 12, 0, 0x80);
    ASK(0x12, 3, 0, 1);
    ANSWER(0x01, 0x12, 3, 0, 0x03);
    ASK(0x0a, 14, 0);
    ANSWER(0x01, 0x0a, 14, 0, 0x01);
    ASK(0x0a, 0, 0);
    ANSWER(0x01, 0x0a, 0, 0, 0x01);
    ASK(0x0a);
    ANSWER(0x01, 0x0a, 0, 0, 0x04);
    ASK(0x18, 0);
    ANSWER(0x01, 0x18, 0, 0, 0x06);
    // nonsense must not write behind the answer
    srand(1);
    for (int i = 0; i < 2000000; i++) {
        uint8_t q[23];
        uint32_t bytes = 1 + rand() % 23;
        for (uint32_t k = 0; k < bytes; k++)
            q[k] = rand() % 3 ? rand() % 20 : rand();
        memset(a, 0xee, sizeof a);
        n = att_request(q, bytes, a);
        CHECK(n <= ATT_MTU && a[ATT_MTU] == 0xee);
    }
    printf("ok   the services of ble_bare\n");
    return 0;
}
