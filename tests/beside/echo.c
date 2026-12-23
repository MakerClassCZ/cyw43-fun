// For tests/beside.py: runs next to the Wi-Fi firmware and answers UDP port 7777 without the Pico.
#include "cyw_chip.h"

CYW_SHARED(uint32_t, table[4]) = {10, 20, 30, 40};
CYW_SHARED(uint8_t, big[60000]);
CYW_SHARED(uint32_t, seen);
CYW_SHARED(uint32_t, answered);
CYW_SHARED(uint32_t, dropped);
CYW_SHARED(uint32_t, idle_passes);
CYW_SHARED(uint32_t, ticks);
CYW_SHARED(uint32_t, loop_passes);


enum { QUEUE = 8 };
static struct {
    uint32_t bytes;
    uint8_t frame[1514];
} queue[QUEUE];
static volatile uint32_t in, out;

bool cyw_wifi_on_packet(const uint8_t *f, uint32_t n) {
    seen++;
    if (n < 42 || n > 1514 || f[0] & 1 || f[12] != 8 || f[13] || f[14] != 0x45 || f[23] != 17)
        return false;
    if ((f[36] << 8 | f[37]) != 7777)
        return false;
    if (in - out == QUEUE)
        dropped++;
    else {
        queue[in % QUEUE].bytes = n;
        memcpy(queue[in % QUEUE].frame, f, n);
        in++;
    }
    return true;
}

static void swap(uint8_t *a, uint8_t *b, int n) {
    while (n--) {
        uint8_t t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

static void tick(void) {
    ticks++;
}

void cyw_setup(void) {
    cyw_timer(10000, tick);
    printf("hello next to Wi-Fi\n");
}

void cyw_loop(void) {
    static uint32_t timer;
    if (cyw_every_ms(&timer, 50))
        loop_passes++;
    idle_passes++;
    if (in == out) {
        cyw_sleep();
        return;
    }
    uint8_t *f = queue[out % QUEUE].frame;  // sender and receiver change places, the checksums stay right
    swap(f, f + 6, 6);
    swap(f + 26, f + 30, 4);
    swap(f + 34, f + 36, 2);
    answered += cyw_wifi_send_packet(f, queue[out % QUEUE].bytes);
    out++;
}

CYW_CALL(uint32_t, add, uint32_t a, uint32_t b) {
    return a + b;
}

CYW_CALL(float, half, float a) {
    printf("half of %.2f\n", a);
    return a / 2;
}

CYW_CALL(uint32_t, primes, uint32_t from, uint32_t to) {
    uint32_t n = 0;
    for (uint32_t x = from | 1; x < to; x += 2) {
        uint32_t d = 3;
        while (d * d <= x && x % d)
            d += 2;
        n += d * d > x;
    }
    return n;
}

CYW_CALL(uint32_t, bad_read, uint32_t address) {
    return REG32(address) + 1;  // LINE bad_read
}

CYW_CALL(void, bad_write, uint32_t address) {
    REG32(address) = 1;  // LINE bad_write
}

CYW_CALL(uint32_t, null, uint32_t at) {
    return *(volatile uint32_t *)at;  // LINE null
}

CYW_CALL(void, bad_jump) {
    ((void (*)(void))table[1])();  // LINE bad_jump
    printf("not here\n");
}

CYW_CALL(uint32_t, deep, uint32_t n) {  // too much stack
    volatile uint32_t a[50];
    a[n % 50] = n;
    return n ? deep(n - 1) + a[n % 50] : 0;
}

CYW_CALL(uint32_t, cycles) {
    return cyw_cycles();
}

CYW_CALL(void, wait_ms, uint32_t ms) {
    cyw_wait_ms(ms);
}
