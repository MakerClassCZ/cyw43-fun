// SPDX-License-Identifier: MIT
// Vectors, start, crash handler and the main loop of a chip program.
#include "cyw_chip.h"

extern uint32_t _sbss[], _ebss[], _etext[];
#ifdef CYW_WIFI
#include "firmware.h"
#ifndef CYW_STACK
#define CYW_STACK 4096
#endif
extern uint32_t _stext[];
#define OWN __attribute__((used, section(".own")))
OWN volatile cyw_box_t cyw_own_box;
OWN volatile cyw_log_t cyw_own_log;
OWN __attribute__((aligned(256))) static uint64_t stack[CYW_STACK / 8];
#define STACK_TOP ((uint32_t)(stack + CYW_STACK / 8))
#elif defined CYW_BT
#define STACK_TOP (CYW_BT_RAM + CYW_BT_RAM_BYTES)
#else
#define STACK_TOP CYW_RAM_TOP
#endif

#ifdef CYW_WIFI
#define STACK_BOTTOM ((uint32_t)stack)
#else
#define STACK_BOTTOM ((uint32_t)_ebss)
#endif

#define SCB_VTOR   REG32(0xE000ED08)
#define SCB_CCR    REG32(0xE000ED14)
#define ACTLR      REG32(0xE000E008)
#define SCB_CFSR   REG32(0xE000ED28)
#define SCB_BFAR   REG32(0xE000ED38)
#define DEMCR      REG32(0xE000EDFC)
#define DWT_CTRL   REG32(0xE0001000)
#define SCB_ICSR   REG32(0xE000ED04)
#define SYST_CTRL  REG32(0xE000E010)
#define SYST_LOAD  REG32(0xE000E014)
#define SYST_VALUE REG32(0xE000E018)
#define SCB_SHPR3  REG32(0xE000ED20)
#define SCB_DFSR   REG32(0xE000ED30)
#define DWT_WATCH(n) ((volatile uint32_t *)0xE0001020 + 4 * (n))  // address, mask, function
#define NVIC_ISER  REG32(0xE000E100)
#define NVIC_SET(n)   ((volatile uint32_t *)0xE000E100)[(n) >> 5]
#define NVIC_CLEAR(n) ((volatile uint32_t *)0xE000E180)[(n) >> 5]
#define NVIC_FORGET(n) ((volatile uint32_t *)0xE000E280)[(n) >> 5]
#ifdef CYW_BT
#define VECTORS 80  // 16 of the CPU and 64 interrupt lines
#else
#define VECTORS 48  // the mailbox follows at 0xc0, so only lines 0 to 31
#endif

#ifdef CYW_WIFI
#define PROGRAM_START ((uint32_t)_stext)
#else
static void start(void);

typedef void (*vector_t)(void);
static vector_t vectors[VECTORS];
#define PROGRAM_START ((uint32_t)&vectors[VECTORS])

__attribute__((naked, used)) static void fault(void) {
    __asm volatile("mov r0, sp\n b cyw_fault_c");
}
#endif

// Return addresses on the stack: values that point into the program, just after a call instruction
static void find_callers(const uint32_t *sp) {
    int n = 0;
    for (int i = 0; i < 4; i++)
        CYW_BOX->arg[i] = 0;
    if ((uint32_t)sp < STACK_BOTTOM)
        return;
    for (; sp < (const uint32_t *)STACK_TOP && n < 4; sp++) {
        uint32_t a = *sp - 1;
        if (a & 1 || a < PROGRAM_START + 4 || a > (uint32_t)_etext)
            continue;
        const uint16_t *next = (const uint16_t *)a;
        bool bl = (next[-2] & 0xf800) == 0xf000 && (next[-1] & 0xd000) == 0xd000;
        bool blx = (next[-1] & 0xff87) == 0x4780;
        if (bl || blx)
            CYW_BOX->arg[n++] = a - 2;
    }
}

static void report(uint32_t *frame, uint32_t status) {
    CYW_BOX->fault_pc = frame[6];
    CYW_BOX->fault_status = status;
    CYW_BOX->fault_addr = SCB_BFAR;
    CYW_BOX->result = frame[5];  // lr
    find_callers(frame + 8);
    CYW_BOX->state = CYW_FAULT;
}

#ifndef CYW_WIFI
__attribute__((used)) void cyw_fault_c(uint32_t *frame) {
    uint32_t number, status = SCB_CFSR;
    __asm volatile("mrs %0, ipsr" : "=r"(number));
    if (number == 12)
        status = DWT_WATCH(1)[2] >> 24 & 1 ? CYW_STACK_FULL : CYW_NULL;
    if (cyw_on_fault(frame))
        return;
    report(frame, status);
    for (;;) {
    }
}

#ifndef CYW_BT
_Static_assert(sizeof(vector_t) * VECTORS <= CYW_BOX_ADDR, "the vectors end where the mailbox starts");
#endif
__attribute__((section(".vec"), used)) static vector_t vectors[VECTORS] = {
    (vector_t)STACK_TOP, start, [2 ... VECTORS - 1] = fault};
#endif

__attribute__((weak)) void cyw_setup(void) {}

__attribute__((weak)) void cyw_loop(void) {
#ifdef CYW_WIFI
    cyw_sleep();
#endif
}

__attribute__((weak)) uint32_t cyw_command(uint32_t command, const uint32_t arg[4]) {
    return ~0u;
}

__attribute__((weak)) bool cyw_on_fault(uint32_t *frame) {
    return false;
}

__attribute__((used)) void *memcpy(void *to, const void *from, __SIZE_TYPE__ n) {
    uint8_t *a = to;
    const uint8_t *b = from;
    if (!(((uintptr_t)a | (uintptr_t)b) & 3)) {
        for (; n >= 32; n -= 32)
            __asm volatile(
                "ldmia %1!, {r3-r6, r8-r10, r12}\n stmia %0!, {r3-r6, r8-r10, r12}"
                : "+r"(a), "+r"(b)::"r3", "r4", "r5", "r6", "r8", "r9", "r10", "r12", "memory");
        for (; n >= 4; n -= 4, a += 4, b += 4)
            *(uint32_t *)a = *(const uint32_t *)b;
    }
    while (n--)
        *a++ = *b++;
    return to;
}

__attribute__((used)) void *memset(void *to, int value, __SIZE_TYPE__ n) {
    uint8_t *a = to;
    uint32_t word = (uint8_t)value * 0x01010101u;
    for (; n && ((uintptr_t)a & 3); n--)
        *a++ = value;
    for (; n >= 4; n -= 4, a += 4)
        *(uint32_t *)a = word;
    while (n--)
        *a++ = value;
    return to;
}

#ifndef CYW_WIFI
void cyw_irq(uint32_t number, void (*handler)(void)) {
    uint32_t bit = 1u << (number & 31);
    if (number >= VECTORS - 16)
        return;
    NVIC_CLEAR(number) = bit;
    __asm volatile("dsb\n isb");
    if (!handler)
        return;
#ifdef CYW_BT
    vectors[16 + number] = handler;
#else
    uint32_t was = cyw_lock();  // the first vectors lie where the watchpoint guards address 0
    vectors[16 + number] = handler;
    cyw_unlock(was);
#endif
    NVIC_FORGET(number) = bit;
    NVIC_SET(number) = bit;
    __asm volatile("cpsie i");
}
#endif

// ---- Time ---------------------------------------------------------------------------------------

#ifdef CYW_BT
#define TICKS()   (-REG32(BT_TIMER1_VALUE))  // goes on at 1 MHz during cyw_sleep()
#define TICKS_5US 5
#else
#define TICKS()   cyw_cycles()
#define TICKS_5US CYW_CYCLES_5US
#endif
// Two copies, so that an interrupt always finds a whole one. Only the program itself moves them on.
static volatile struct {
    uint32_t ticks, us, ms, rest;
} times[2];
static volatile uint32_t time_now;

static uint32_t get_time(bool want_ms) {
    uint32_t i = time_now, unit = TICKS_5US, d = TICKS() - times[i].ticks, n = d / unit, handler;
    uint32_t us = n * 5 + d % unit * 5 / unit;
    uint32_t t = want_ms ? times[i].ms + (times[i].rest + us) / 1000 : times[i].us + us;
    __asm volatile("mrs %0, ipsr" : "=r"(handler));
    if (n > 200000 && !handler) {
        times[!i].ticks = times[i].ticks + n * unit;
        times[!i].us = times[i].us + n * 5;
        times[!i].ms = times[i].ms + (times[i].rest + n * 5) / 1000;
        times[!i].rest = (times[i].rest + n * 5) % 1000;
        time_now = !i;
    }
    return t;
}

uint32_t cyw_time_us(void) {
    return get_time(false);
}

uint32_t cyw_time_ms(void) {
    return get_time(true);
}

bool cyw_every_ms(uint32_t *timer, uint32_t ms) {
    uint32_t now = cyw_time_ms(), late = now - *timer;
    if (late < ms)
        return false;
    *timer = late < 2 * ms ? *timer + ms : now;  // no drift, but do not catch up what was missed
    return true;
}

#ifndef CYW_BT
bool cyw_queue_push(cyw_queue_t *q, uint32_t slots, uint32_t size, const void *item) {
    uint32_t was = cyw_lock(), in = q->in, next = in + 1 < slots ? in + 1 : 0;
    bool room = next != *(volatile uint32_t *)&q->out;
    if (room) {
        memcpy((uint8_t *)(q + 1) + in * size, item, size);
        __asm volatile("dmb" ::: "memory");
        q->in = next;
    } else
        q->lost++;
    cyw_unlock(was);
    return room;
}
#endif

static void (*timer_handler)(void);

#ifdef CYW_BT
static void timer_irq(void) {
    REG32(BT_TIMER2_CLEAR) = 1;
    if (timer_handler)
        timer_handler();
}

void cyw_timer(uint32_t us, void (*handler)(void)) {
    cyw_irq(CYW_IRQ_TIMER2, 0);
    REG32(BT_TIMER2_CONTROL) = 0;
    REG32(BT_TIMER2_CLEAR) = 1;
    if (!us)
        return;
    timer_handler = handler;
    REG32(BT_TIMER2_LOAD) = us > 1 ? us - 1 : 1;
    REG32(BT_TIMER2_CONTROL) = 0xe2;  // on, periodic, interrupt, 32 bits
    cyw_irq(CYW_IRQ_TIMER2, timer_irq);
}
#else
static uint32_t timer_parts, timer_left;
#ifdef CYW_WIFI
#define vectors ((volatile uint32_t *)0)  // the firmware's table, in RAM
#define VECTOR  (uint32_t)
#else
#define VECTOR
#endif

static void timer_irq(void) {
    if (--timer_left)
        return;
    timer_left = timer_parts;
    if (timer_handler)
        timer_handler();
}

void cyw_timer(uint32_t us, void (*handler)(void)) {
    SYST_CTRL = 0;
    SCB_ICSR = 1u << 25;  // forget a tick that waits
    if (!us)
        return;
    timer_handler = handler;
    uint32_t cycles = us * (uint64_t)CYW_CYCLES_5US / 5;
    timer_left = timer_parts = 1 + ((cycles - 1) >> 24);  // SysTick has a 24-bit reload
    uint32_t was = cyw_lock();
    SCB_SHPR3 |= 0xffu << 24;           // the last in line
    vectors[15] = VECTOR timer_irq;
    cyw_unlock(was);
    SYST_LOAD = cycles / timer_parts - 1;
    SYST_VALUE = 0;
    SYST_CTRL = 7;  // CPU clock, interrupt, on
    __asm volatile("cpsie i");
}
#endif

#define DMA_PART 4095u  // transfers of one descriptor
typedef struct {
    uint32_t from, to, next, control;
} dma_item_t;
static dma_item_t dma_items[CYW_DMA_CHANNELS][8];

// The DMA sees memory as the Bluetooth CPU does.
static uint32_t dma_address(const volatile void *p) {
    uint32_t a = (uint32_t)p;
#ifndef CYW_BT
    a += a < CYW_RAM_BYTES ? CYW_BT_SEES : -CYW_BT_WINDOW;
#endif
    return a;
}

bool cyw_dma_start(uint32_t channel, void *to, const void *from, uint32_t bytes) {
    uint32_t words = !(((uint32_t)to | (uint32_t)from | bytes) & 3), shift = words ? 2 : 0;
    uint32_t n = bytes >> shift, base = CYW_DMA_CHANNEL(channel);
    if (channel >= CYW_DMA_CHANNELS || !n || n > 8 * DMA_PART || cyw_dma_busy(channel))
        return false;
    // above 48 MHz the Bluetooth CPU hangs when it writes to the Wi-Fi RAM during a long copy
    if ((REG32(CYW_DMA_BASE - BT_DMA + BT_PLL_MULTIPLY) & BT_PLL_MULTIPLY_N_M) > 0x1488e)
        return false;
    dma_item_t *item = dma_items[channel];
    uint32_t a = dma_address(from), b = dma_address(to);
    for (;; item++) {
        uint32_t part = n < DMA_PART ? n : DMA_PART;
        n -= part;
        item->from = a;
        item->to = b;
        item->next = n ? dma_address(item + 1) : 0;
        // bursts of 32, both addresses grow, interrupt after the last part
        item->control = part | 4u << 12 | 4u << 15 | shift << 18 | shift << 21 | 3u << 26 |
                        (n ? 0 : 1u << 31);
        if (!n)
            break;
        a += part << shift;
        b += part << shift;
    }
    __asm volatile("dsb");
    REG32(CYW_DMA_BASE + 0x30) = 1;
    REG32(CYW_DMA_BASE + 0x08) = 1u << channel;
    REG32(CYW_DMA_BASE + 0x10) = 1u << channel;
    const uint32_t *first = (const uint32_t *)dma_items[channel];
    for (int i = 0; i < 4; i++)
        REG32(base + 4 * i) = first[i];
#ifdef CYW_BT
    if (NVIC_ISER & 1u << CYW_IRQ_DMA) {  // else the end would stay noted and interrupt later
        REG32(base + 0x10) = 1 | 3u << 14;
        return true;
    }
#endif
    REG32(base + 0x10) = 1;
    return true;
}

// CYW_CALL() functions are called by address, smaller numbers go to cyw_command().
static uint32_t run_command(void) {
    typedef uint32_t (*function_t)(uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t command = CYW_BOX->cmd, arg[4];
    for (int i = 0; i < 4; i++)
        arg[i] = CYW_BOX->arg[i];
    if (command >= 0x400)
        return ((function_t)(command | 1))(arg[0], arg[1], arg[2], arg[3]);
    return cyw_command(command, arg);
}

static void main_loop(void) {
    for (uint32_t last = 0, n = 0; CYW_BOX->state == CYW_ALIVE;) {
        uint32_t seq = CYW_BOX->seq;
        if (seq != last) {
            last = seq;
            __asm volatile("dmb");
            CYW_BOX->result = run_command();
            __asm volatile("dmb");
            CYW_BOX->done = seq;
        } else {
            cyw_loop();
        }
        cyw_time_us();
        CYW_BOX->beat = ++n;
    }
}

#ifndef CYW_WIFI
__attribute__((noreturn)) static void start(void) {
#ifdef CYW_BT
    // Interrupts stay on, though none is enabled: with "cpsid i" the bus stops answering others.
    SCB_VTOR = CYW_BT_RAM;
    REG32(BT_TIMER1_CONTROL) = 0;
    REG32(BT_TIMER1_LOAD) = ~0u;
    REG32(BT_TIMER1_CONTROL) = 0x82;  // on, runs freely, 32 bits
#endif
    DEMCR |= 1u << 24 | 1u << 16;  // cycle counter and watchpoints on
    DWT_CTRL |= 1;
    SCB_CCR |= 1u << 4;  // a division by zero is a crash
    ACTLR |= 2;          // no write buffer, so that a bad write crashes at its own line
    DWT_WATCH(1)[2] = 0;  // the last program may have left it on, inside our .bss
    for (uint32_t *p = _sbss; p < _ebss; p++)
        *p = 0;
#ifndef CYW_BT
    REG32(CC_CLOCK) |= CC_CLOCK_REQ_M;  // else the time stands still in cyw_sleep()
    REG32(0x3c0) = 0x08070a;  // the AES of the ROM wants its rounds here, as the Wi-Fi firmware has them
#endif
    DWT_WATCH(0)[0] = 0;  // any access to 0 to 0x7f
    DWT_WATCH(0)[1] = 7;
    DWT_WATCH(0)[2] = 7;
    DWT_WATCH(1)[0] = (STACK_BOTTOM + 511) & ~255u;  // a write to the last bytes of the stack
    DWT_WATCH(1)[1] = 8;
    DWT_WATCH(1)[2] = 6;
    __asm volatile("cpsie i");
    times[0].ticks = TICKS();
    cyw_setup();
    CYW_BOX->state = CYW_ALIVE;
    main_loop();
    for (;;) {
    }
}
#endif

#ifdef CYW_WIFI
// The loader calls start(). The program has a stack of its own (PSP), the interrupts of the firmware
// stay on the old one (MSP). It ends when the host changes the state, or after a crash.
static const uint8_t faults[] = {3, 4, 5, 6, 7, 12};  // 12 = a watchpoint
static uint32_t old_vectors[16], old_actlr;
static fw_to_host_t to_host;

static int packet_in(void *from, void *to, fw_packet_t *packet) {
    if (packet->bytes > FW_BUS_HEADER + 14 &&
        cyw_wifi_on_packet(packet->data + FW_BUS_HEADER, packet->bytes - FW_BUS_HEADER)) {
        fw_packet_free(packet);
        return 0;
    }
    return to_host(from, to, packet);
}

bool cyw_wifi_send_packet(const void *frame, uint32_t bytes) {
    if (bytes < 14 || bytes > 1514)
        return false;
    uint32_t was = cyw_lock();
    uint32_t *wl = FW_WL;
    fw_packet_t *p = fw_packet_new(((uint32_t *)wl[1])[5], bytes);
    cyw_unlock(was);
    if (!p)
        return false;
    memcpy(p->data, frame, bytes);
    was = cyw_lock();
    int e = fw_packet_send(wl[2], p, 0);
    cyw_unlock(was);
    return !e;
}

#define UNUSED 0x5354414bu
uint32_t cyw_stack_left(void) {
    const volatile uint32_t *p = (uint32_t *)STACK_BOTTOM + 64;  // not where the watchpoint is
    while (*p == UNUSED)
        p++;
    return (uint32_t)p - STACK_BOTTOM - 256;
}

static void let_go(void) {
    if (timer_handler)
        cyw_timer(0, 0);
    uint32_t was = cyw_lock();
    if (to_host)
        FW_TO_HOST = to_host;
    to_host = 0;
    for (uint32_t i = 0; i < sizeof faults; i++)
        vectors[faults[i]] = old_vectors[faults[i]];
    vectors[15] = old_vectors[15];
    REG32(CC_CLOCK) &= ~CC_CLOCK_REQ_M;
    DWT_WATCH(1)[2] = 0;
    ACTLR = old_actlr;
    cyw_unlock(was);
}

__attribute__((naked)) static void leave(void) {
    __asm volatile("mov r0, #0\n msr control, r0\n isb\n pop {r4-r11, pc}");
}

// Returns the handler to go on with, 0 = back to frame
__attribute__((used)) uint32_t cyw_fault_c(uint32_t *frame, uint32_t *msp) {
    uint32_t number, status = SCB_CFSR;
    __asm volatile("mrs %0, ipsr" : "=r"(number));
    if (number == 12)  // the firmware's own watchpoint 0 guards addresses 0 to 0x7f, our 1 the stack
        status = DWT_WATCH(1)[2] >> 24 & 1 ? CYW_STACK_FULL : CYW_NULL;
    if (frame == msp) {  // in an interrupt: the firmware goes down too
        if (frame[6] >= PROGRAM_START && frame[6] < (uint32_t)_etext)
            report(frame, status);
        return old_vectors[number];
    }
    if (cyw_on_fault(frame))
        return 0;
    report(frame, status);
    SCB_DFSR = SCB_DFSR;
    SCB_CFSR = SCB_CFSR;
    REG32(0xE000ED2C) = REG32(0xE000ED2C);
    let_go();
    frame[6] = (uint32_t)leave & ~1u;
    frame[7] = 1u << 24;
    return 0;
}

__attribute__((naked)) static void fault(void) {
    __asm volatile("mrs r1, msp\n tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n"
                   " push {r4, lr}\n bl cyw_fault_c\n pop {r4, lr}\n"
                   " cmp r0, #0\n it ne\n bxne r0\n bx lr");
}

__attribute__((used)) static void run(void) {
    DEMCR |= 1u << 24;
    DWT_CTRL |= 1;
    for (uint32_t *p = _sbss; p < _ebss; p++)
        *p = 0;
    for (volatile uint32_t *p = (uint32_t *)stack; (uint32_t)p < (uint32_t)&p - 64; p++)
        *p = UNUSED;
    uint32_t was = cyw_lock();
    old_vectors[15] = vectors[15];
    for (uint32_t i = 0; i < sizeof faults; i++) {
        old_vectors[faults[i]] = vectors[faults[i]];
        vectors[faults[i]] = (uint32_t)fault | 1;
    }
    REG32(CC_CLOCK) |= CC_CLOCK_REQ_M;  // else the time stands still in cyw_sleep()
    DWT_WATCH(1)[0] = STACK_BOTTOM;  // a write to the last 256 bytes
    DWT_WATCH(1)[1] = 8;
    DWT_WATCH(1)[2] = 6;
    old_actlr = ACTLR;
    ACTLR = old_actlr | 2;  // no write buffer, so that a bad write crashes at its own line
    cyw_unlock(was);
    times[0].ticks = TICKS();
    cyw_setup();
    if (cyw_wifi_on_packet && (uint32_t)FW_TO_HOST == FW_TO_HOST_ROM) {
        to_host = FW_TO_HOST;
        FW_TO_HOST = packet_in;
    }
    CYW_BOX->state = CYW_ALIVE;
    main_loop();
    let_go();
    CYW_BOX->state = 0;
}

__attribute__((naked, used, section(".text.first"))) void cyw_start(void) {
    __asm volatile("push {r4-r11, lr}\n msr psp, %0\n mov r0, #2\n msr control, r0\n isb\n"
                   " bl run\n b %1" ::"r"(STACK_TOP), "i"(leave));
}
#endif
