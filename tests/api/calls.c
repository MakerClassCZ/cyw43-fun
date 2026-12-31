// Structures, arrays and shared variables; the host side is api.c
#include "cyw_chip.h"
#include "calls.h"
#ifndef CYW_BT
#include "rom.h"
#endif

CYW_SHARED(uint32_t, count) = 5;
CYW_SHARED(int8_t, small) = -3;
CYW_SHARED(bool, flag);
CYW_SHARED(volatile uint32_t, go);
CYW_SHARED(float, half) = 0.5f;
CYW_SHARED(question_t, last);
CYW_SHARED(answer_t, lines[LINES]);
CYW_SHARED(uint8_t, bytes[1001]);

CYW_CALL(int, get, const question_t *q, answer_t *a) {
    last = *q;
    a->sum = (uint64_t)q->number * q->kind + (uint32_t)q->f;
    a->minus = -q->kind;
    for (int i = 0; i < 21; i++)
        a->text[i] = q->text[20 - i];
    count++;
    return q->number;
}

CYW_CALL(void, twice, const int16_t in[WORDS], int16_t out[WORDS], uint32_t add) {
    for (int i = 0; i < WORDS; i++)
        out[i] = 2 * in[i] + add;
}

CYW_CALL(void, minmax, const uint8_t in[13], uint32_t low[1], uint32_t high[1]) {
    low[0] = ~0u;
    high[0] = 0;
    for (int i = 0; i < 13; i++) {
        low[0] = in[i] < low[0] ? in[i] : low[0];
        high[0] = in[i] > high[0] ? in[i] : high[0];
    }
}

CYW_CALL(uint32_t, check_bytes) {  // the sum, to see what cyw_write() did to the neighbours
    uint32_t sum = 0;
    for (int i = 0; i < 1001; i++)
        sum += bytes[i] * (i + 1);
    return sum;
}

CYW_CALL(uint32_t, slow, uint32_t e) {  // e is also a local name in the generated wrapper
    cyw_wait_ms(e);
    return e;
}

CYW_QUEUE(answer_t, jobs, 5);
CYW_QUEUE(uint8_t, odd, 100);
static volatile uint32_t ticks;

CYW_CALL(uint32_t, make, uint32_t from, uint32_t n) {  // how many fitted
    uint32_t good = 0;
    for (uint32_t i = 0; i < n; i++)
        good += cyw_push(jobs, &((answer_t){.sum = from + i, .minus = -(int)i}));
    return good;
}

static void tick(void) {
    uint8_t x = ticks++;
    cyw_push(odd, &x);
}

CYW_CALL(void, start_ticks, uint32_t us) {
    ticks = 0;
    cyw_timer(us, tick);
}

CYW_CALL(uint32_t, nap, uint32_t n) {  // sleeps until n more ticks, returns the us
    uint32_t start = ticks, t = cyw_time_us();
    cyw_sleep_until(ticks - start >= n);
    return cyw_time_us() - t;
}

static bool sleepy;
void cyw_loop(void) {
    if (sleepy)
        cyw_sleep();
}

CYW_CALL(uint32_t, now_us, bool sleep) {
    sleepy = sleep;
    return cyw_time_us();
}

CYW_CALL(uint32_t, now_ms) {
    return cyw_time_ms();
}

CYW_CALL(uint32_t, wait_go) {
    uint32_t t = cyw_time_ms();
    while (!go) {
    }
    return cyw_time_ms() - t;
}

static uint32_t deep(uint32_t n) {
    volatile uint32_t room[20] = {n};
    return n == ~0u ? 0 : deep(n + 1) + room[n % 20];
}

CYW_CALL(uint32_t, overflow) {
    return deep(0);
}

static volatile uint32_t zero;
CYW_CALL(uint32_t, null_read) {
    return REG32(zero + 8);
}

CYW_CALL(void, null_write) {
    REG32(zero) = 1;
}

CYW_CALL(uint32_t, crash) {
    return REG32(0x30000000) + 1;
}

// Known results of the ROM functions, one bit for every wrong one
static uint32_t wrong(const void *a, const char *hex) {
    const uint8_t *p = a;
    for (; *hex; hex += 2, p++) {
        int h = (hex[0] % 32 + 9) % 25, l = (hex[1] % 32 + 9) % 25;  // small letters and digits
        if (*p != h * 16 + l)
            return 1;
    }
    return 0;
}

#ifndef CYW_WIFI
CYW_CALL(void, hang, uint32_t how, uint32_t ms) {  // ended by the watchdog
    cyw_watchdog(ms);
    if (how == 1)
        cyw_lock();
    if (how == 2)
        REG32(0x50000000);  // a crash
    if (how == 3)
        REG32(0x18001120);  // the MAC is in reset, that blocks the bus
    for (;;) {
    }
}
CYW_CALL(void, watchdog, uint32_t ms) {
    cyw_watchdog(ms);
}
#endif

CYW_CALL(uint32_t, rom_crypto) {
    uint32_t context[28], schedule[60], r = 0;
    uint8_t d[32], key[16];
    r |= (~CYW_ROM(ROM_CRC32, (uint32_t)"123456789", 9, ~0u) != 0xcbf43926) << 0;
    CYW_ROM(ROM_MD5_INIT, (uint32_t)context);
    CYW_ROM(ROM_MD5_UPDATE, (uint32_t)context, "abc", 3);
    CYW_ROM(ROM_MD5_FINAL, (uint32_t)d, context);
    r |= wrong(d, "900150983cd24fb0d6963f7d28e17f72") << 1;
    CYW_ROM(ROM_SHA1_INIT, (uint32_t)context);
    CYW_ROM(ROM_SHA1_UPDATE, (uint32_t)context, "abc", 3);
    CYW_ROM(ROM_SHA1_FINAL, (uint32_t)context, d);
    r |= wrong(d, "a9993e364706816aba3e25717850c26c9cd0d89d") << 2;
    CYW_ROM(ROM_SHA256_INIT, (uint32_t)context);
    CYW_ROM(ROM_SHA256_UPDATE, (uint32_t)context, "abc", 3);
    CYW_ROM(ROM_SHA256_FINAL, (uint32_t)d, context);
    r |= wrong(d, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") << 3;
    for (int i = 0; i < 16; i++) {
        key[i] = i;
        d[i] = i * 0x11;
    }
    uint32_t rounds = CYW_ROM(ROM_AES_KEY_ENCRYPT, (uint32_t)schedule, key, 128);
    CYW_ROM(ROM_AES_ENCRYPT, (uint32_t)schedule, rounds, d, d);
    r |= wrong(d, "69c4e0d86a7b0430d8cdb78070b4c55a") << 4;
    rounds = CYW_ROM(ROM_AES_KEY_DECRYPT, (uint32_t)schedule, key, 128);
    CYW_ROM(ROM_AES_DECRYPT, (uint32_t)schedule, rounds, d, d);
    r |= wrong(d, "00112233445566778899aabbccddeeff") << 5;
    return r;
}
