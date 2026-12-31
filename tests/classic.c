// The messages of examples/classic_bare: what a computer sends after it connects, and messages
// that make no sense
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "proto.h"

static uint8_t a[96];
static uint32_t n;
static bool end;

#define CHECK(x) ((x) ? (void)0 : (printf("line %d: %s\n", __LINE__, #x), exit(1)))
#define ASK(f, ...)                                                                                \
    (memset(a, 0xee, sizeof a),                                                                    \
     n = f((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}), a),             \
     CHECK(n <= L2CAP_MOST), CHECK(a[L2CAP_MOST] == 0xee))
#define ANSWER(...)                                                                                \
    CHECK(n == sizeof((const uint8_t[]){__VA_ARGS__}) &&                                           \
          !memcmp(a, (const uint8_t[]){__VA_ARGS__}, n))

static uint32_t lmp(const uint8_t *in, uint32_t bytes, uint8_t *out) {
    return lmp_request(in, bytes, out, &end);
}

int main(void) {
    static classic_shared_t s = {.name = "Pico classic device"};
    shared = &s;
    // link management, as a computer with Windows asks
    ASK(lmp, 39 << 1, 0xff, 0xff, 0xff, 0xfe, 0xdb, 0xfd, 0x7b, 0x87);
    ANSWER(40 << 1, 0, 0, 0, 0, 0, 0, 0, 0);
    ASK(lmp, 37 << 1, 11, 0x31, 0x01, 0x10, 0x23);
    ANSWER(38 << 1, 8, 0xff, 0xff, 0, 0);
    ASK(lmp, 51 << 1);
    ANSWER(3 << 1, 51);
    ASK(lmp, 49 << 1);
    ANSWER(49 << 1 | 1);
    ASK(lmp, 1 << 1, 0);
    ANSWER(2 << 1, 0, 19, 'P', 'i', 'c', 'o', ' ', 'c', 'l', 'a', 's', 's', 'i', 'c', ' ', 'd');
    ASK(lmp, 1 << 1, 14);
    ANSWER(2 << 1, 14, 19, 'e', 'v', 'i', 'c', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 0);
    ASK(lmp, 1 << 1, 200);
    ANSWER(2 << 1, 200, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    ASK(lmp, 45 << 1, 1);  // a notice
    CHECK(n == 0);
    ASK(lmp, 8 << 1 | 1, 1, 2, 3);  // pairing
    ANSWER(4 << 1 | 1, 8, 0x18);
    ASK(lmp, 127 << 1, 25, 1, 0, 0);  // pairing of newer devices
    ANSWER(127 << 1, 2, 127, 25, 0x1a);
    ASK(lmp, 60 << 1, 1, 2, 3);  // unknown to us
    ANSWER(4 << 1, 60, 0x1a);
    CHECK(!end);
    ASK(lmp, 7 << 1, 0x13);
    CHECK(n == 0 && end);
    // L2CAP: echo, questions, connection to a service
    ASK(l2cap_request, 8, 0, 1, 0, 8, 7, 4, 0, 'p', 'i', 'n', 'g');
    ANSWER(8, 0, 1, 0, 9, 7, 4, 0, 'p', 'i', 'n', 'g');
    CHECK(s.echoes == 1);
    ASK(l2cap_request, 6, 0, 1, 0, 10, 0x5a, 2, 0, 2, 0);
    ANSWER(8, 0, 1, 0, 11, 0x5a, 4, 0, 2, 0, 1, 0);
    ASK(l2cap_request, 8, 0, 1, 0, 2, 0x5b, 4, 0, 3, 0, 0x40, 0);
    ANSWER(12, 0, 1, 0, 3, 0x5b, 8, 0, 0, 0, 0x40, 0, 2, 0, 0, 0);
    ASK(l2cap_request, 4, 0, 1, 0, 6, 9, 0, 0);  // disconnection of a channel that does not exist
    ANSWER(6, 0, 1, 0, 1, 9, 2, 0, 0, 0);
    ASK(l2cap_request, 8, 0, 0x40, 0, 8, 7, 4, 0, 'p', 'i', 'n', 'g');  // another channel
    CHECK(n == 0);
    ASK(l2cap_request, 9, 0, 1, 0, 8, 7, 4, 0, 'p', 'i', 'n', 'g');  // wrong length
    CHECK(n == 0);
    {  // the longest frame, and one byte more
        uint8_t in[L2CAP_MOST + 1] = {L2CAP_MOST - 4, 0, 1, 0, 8, 3, L2CAP_MOST - 8, 0};
        for (int i = 8; i < L2CAP_MOST; i++)
            in[i] = i;
        memset(a, 0xee, sizeof a);
        n = l2cap_request(in, L2CAP_MOST, a);
        CHECK(n == L2CAP_MOST && a[4] == 9 && !memcmp(a + 8, in + 8, L2CAP_MOST - 8) && a[L2CAP_MOST] == 0xee);
        in[0]++, in[6]++;
        CHECK(l2cap_request(in, L2CAP_MOST + 1, a) == 0);
    }
    // nonsense must not write past the answer or read past the message
    srand(1);
    for (int i = 0; i < 2000000; i++) {
        uint8_t *in = malloc(80);  // its own block, so that the sanitizer sees a read past the end
        uint32_t bytes = rand() % 80;
        uint8_t *exact = malloc(bytes ? bytes : 1);
        for (uint32_t k = 0; k < bytes; k++)
            exact[k] = in[k] = i & 1 ? rand() : (uint8_t[]){8, 0, 1, 0, 8, 1, 4, 0, 2, 10, 39 << 1, 1 << 1}[rand() % 12];
        memset(a, 0xee, sizeof a);
        n = i & 2 ? lmp(exact, bytes, a) : l2cap_request(exact, bytes, a);
        CHECK(n <= (i & 2 ? PROTO_MOST : L2CAP_MOST) && a[i & 2 ? PROTO_MOST : L2CAP_MOST] == 0xee);
        free(in);
        free(exact);
    }
    puts("ok");
    return 0;
}
