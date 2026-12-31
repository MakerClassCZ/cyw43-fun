// For tests/board.py, built for both CPUs: named calls, numbered commands, printf and crashes.
#include <math.h>
#include <string.h>
#include "cyw_chip.h"

uint32_t table[4] = {10, 20, 30, 40};
#ifdef CYW_BT
#define CYW_CRASH 0x2ff00000  // together with 0x100000: nothing answers there
#else
#define CYW_CRASH 0
#endif
static volatile uint32_t *const shared = CYW_WIFI_RAM(0x40000);

void cyw_setup(void) {
    printf("hello from %lu MHz\n", CYW_BOX->mhz);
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

CYW_CALL(float, mix, float a, int8_t b, bool c, uint16_t d) {
    return a * b + (c ? 0.5f : 0) - d;
}

CYW_CALL(int, negative, int a) {
    return -a;
}

CYW_CALL(int, start, int a) {  // start.c has a static start() too
    return a + 1;
}

CYW_CALL(void, fill, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        shared[i] = i * 3 + 1;
}

CYW_CALL(void, formats) {
    printf("%d %5d|%-5d|%05d %+d %u %x %#X %08lx\n", -7, 42, 42, -42, 7, 4000000000u, 0xbeef,
           0xbeef, 0x1234ul);
    printf("%c %s %.2s %6s| %% %lld %llx\n", 'c', "text", "cut", "wide", -5000000000ll,
           0x123456789abcull);
    printf("%f %.2f %8.3f| %.0f %.1f\n", 3.25, -0.005, 2.0 / 3, 2.6, 9.96);
    printf("%p %.3d %.100d\n", (void *)0x1234, 5, 1);
}

CYW_CALL(void, many, uint32_t lines) {
    for (uint32_t i = 0; i < lines; i++)
        printf("line %lu\n", i);
}

CYW_CALL(void, slow, uint32_t ms) {
    cyw_wait_ms(ms);
}

__attribute__((noinline)) static uint32_t inner(uint32_t a) {
    printf("inner\n");
    a = REG32(a);  // LINE bad_deep
    printf("no\n");
    return a;
}

__attribute__((noinline)) static uint32_t outer(uint32_t a) {
    return inner(a) + 1;  // CALLER bad_deep
}

CYW_CALL(uint32_t, bad_deep) {
    return outer(0x30000000) + sqrtf(4) + strlen("abc");  // CALLER bad_deep
}

CYW_CALL(uint32_t, bad_read) {
    return REG32(0x30000000) + 1;  // LINE bad_read
}

CYW_CALL(void, bad_write) {
#ifdef CYW_BT
    REG32(0x30000000) = 1;  // LINE bad_write
#else
    REG32(0x100000) = 1;  // LINE bad_write; most other empty addresses hang this CPU instead
#endif
}

CYW_CALL(int, divide, int a, int b) {
    int q = a / b;  // LINE divide
    printf("%d\n", q);
    return q;
}

CYW_CALL(void, bad_jump) {
    ((void (*)(void))table[1])();  // LINE bad_jump
    printf("not here\n");
}

CYW_CALL(uint32_t, delay_us, uint32_t us) {
    uint32_t start = cyw_time_us();
    cyw_wait_us(us);
    return cyw_time_us() - start;
}

static volatile uint32_t ticks, passes;
static bool sleepy;

static void tick(void) {
    ticks++;
}

CYW_CALL(uint32_t, count_ticks, uint32_t us, uint32_t ms) {
    ticks = 0;
    cyw_timer(us, tick);
    cyw_wait_ms(ms);
    cyw_timer(0, 0);
    uint32_t n = ticks;
    cyw_wait_ms(5);
    return ticks == n ? n : ~0u;
}

CYW_CALL(void, sleep_in_loop, uint32_t us) {
    sleepy = us != 0;
    cyw_timer(us, tick);
}

#ifdef CYW_BT
CYW_CALL(uint32_t, cycles_in_ms, uint32_t ms) {
    uint32_t t = cyw_time_us(), c;
    while (cyw_time_us() == t) {
    }
    t = cyw_time_us(), c = cyw_cycles();
    while (cyw_time_us() - t < ms * 1000) {
    }
    return cyw_cycles() - c;
}
#endif

CYW_CALL(uint32_t, now_us) {
    return cyw_time_us();
}

CYW_CALL(uint32_t, now_ms) {
    return cyw_time_ms();
}

CYW_CALL(uint32_t, tenths) {  // how many times 100 ms have passed
    return passes;
}

void cyw_loop(void) {
    static uint32_t timer;
    if (cyw_every_ms(&timer, 100))
        passes++;
    if (sleepy)
        cyw_sleep();
}

static void bad_tick(void) {
    REG32(0x100000 + CYW_CRASH) = 1;  // LINE bad_handler
}

CYW_CALL(void, bad_handler) {
    cyw_timer(100, bad_tick);
    cyw_wait_ms(10);
}

// Offsets are in the Wi-Fi RAM.
CYW_CALL(bool, dma, uint32_t channel, uint32_t to, uint32_t from, uint32_t bytes) {
    return cyw_dma_start(channel, CYW_WIFI_RAM(to), CYW_WIFI_RAM(from), bytes);
}

CYW_CALL(bool, dma_twice) {
    cyw_dma_start(0, CYW_WIFI_RAM(0x60000), CYW_WIFI_RAM(0x40000), 64000);
    return cyw_dma_start(0, CYW_WIFI_RAM(0x60000), CYW_WIFI_RAM(0x40000), 4);
}

CYW_CALL(bool, dma_busy, uint32_t channel) {
    return cyw_dma_busy(channel);
}

CYW_CALL(uint32_t, copy, uint32_t to, uint32_t from, uint32_t bytes) {
    uint32_t t = cyw_cycles();
    memcpy(CYW_WIFI_RAM(to), CYW_WIFI_RAM(from), bytes);
    return cyw_cycles() - t;
}

CYW_CALL(uint32_t, dma_own) {  // from and to variables of this program, three channels at once
    static uint32_t a[3][500], b[3][500];
    uint32_t bad = 0;
    for (int i = 0; i < 1500; i++)
        a[i / 500][i % 500] = i * 7;
    for (int i = 0; i < 3; i++)
        bad += !cyw_dma_start(i, b[i], a[i], sizeof(a[i]));
    bad += cyw_dma_start(3, b, a, 4);
    for (int i = 0; i < 3; i++)
        while (cyw_dma_busy(i)) {
        }
    for (int i = 0; i < 1500; i++)
        bad += b[i / 500][i % 500] != i * 7u;
    return bad;
}

#ifdef CYW_BT
static volatile bool finished;

static void dma_end(void) {
    REG32(BT_DMA_DONE_CLEAR) = 1;
    finished = true;
}

CYW_CALL(uint32_t, dma_sleep) {  // us, asleep until the interrupt
    finished = false;
    cyw_irq(CYW_IRQ_DMA, dma_end);
    uint32_t t = REG32(BT_TIMER1_VALUE);
    cyw_dma_start(0, CYW_WIFI_RAM(0x60000), CYW_WIFI_RAM(0x40000), 64000);
    while (!finished)
        cyw_sleep();
    t -= REG32(BT_TIMER1_VALUE);
    cyw_irq(CYW_IRQ_DMA, 0);
    return t;
}
#endif

uint32_t cyw_command(uint32_t command, const uint32_t arg[4]) {
    if (command == 1)
        return arg[0] + arg[1] + arg[2] + arg[3];
    if (command == 4) {
#ifdef CYW_BT
        return cyw_bt_random();
#endif
    }
    return ~0u;
}
