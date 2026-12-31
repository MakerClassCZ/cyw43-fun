// Chip-side API for programs running on one of the two Cortex-M3 CPUs of the CYW43439.
//   Wi-Fi CPU:      Cortex-M3 at 96 MHz, 512 KB of RAM at address 0
//   Bluetooth CPU:  Cortex-M3 at 48 MHz, 128 KB of RAM at 0x200000 and 32 KB at 0xd8000
//                   (section .ram2)
// A program built with WIFI runs on the Wi-Fi CPU alongside the vendor firmware. The CPU then runs
// at about 82 MHz and the firmware has priority.
// There is no operating system and no malloc(). string.h and math.h work, printf() goes to the
// host.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cyw/box.h"
#include "cyw/error.h"
#include "cyw/regs.h"

// ---- Functions and variables defined by your program (all optional) ----------------------------

void cyw_setup(void);  // runs once, before cyw_run() returns on the host
// Called repeatedly. Host calls are handled between two iterations, and cyw_loop() does not run
// during a call. Use cyw_timer() for work that must continue meanwhile.
void cyw_loop(void);

// CYW_CALL() defines a function the host can call. In a program named chip,
//     CYW_CALL(uint32_t, add, uint32_t a, uint32_t b) { return a + b; }
// generates this host function:
//     int chip_add(uint32_t a, uint32_t b, uint32_t *result);
// Up to 4 arguments: integers up to 32 bits, bool, float, and structures or arrays, which are
// copied:
//     CYW_CALL(void, get, const question_t *q, answer_t *a)    // chip_get(&q, &a)
//     CYW_CALL(int, mean, const int16_t samples[256])          // chip_mean(samples, &result)
// const data is copied to the chip. Data without const is copied back to the host, so the function
// must fill it completely. The pointers are valid only during the call. Declare shared types in a
// header and list it after HEADERS in cyw_add_program().
//
// CYW_SHARED() defines a global variable the host can read and write while the program runs:
//     CYW_SHARED(uint32_t, count) = 5;     // chip_read_count(&n), chip_write_count(n)
//     CYW_SHARED(line_t, lines[8]);        // chip_read_lines(first, how_many, lines), chip_write_lines()
// Add volatile if chip code polls it for a change by the host.
//
// CYW_QUEUE() defines a FIFO queue of results for the host:
//     CYW_QUEUE(line_t, lines, 8);         // capacity 8; chip_pop_lines(to, most), chip_lost_lines(&n)
//     cyw_push(lines, &line);              // copies the item; false = full, item dropped. Interrupt-safe
//
// BT programs cannot use CYW_SHARED(), CYW_QUEUE(), or structures and arrays as arguments, because
// the host cannot safely access Bluetooth RAM while the program runs. Keep such data in a program
// on the Wi-Fi CPU, see CYW_WIFI_RAM().
#ifdef CYW_SCAN
#define CYW_CALL(type, name, ...) cyw_scan(__LINE__, #type, #name, #__VA_ARGS__) type name(__VA_ARGS__)
#define CYW_SHARED(type, name) cyw_scan_shared(__LINE__, #type, #name) type name
#define CYW_QUEUE(type, name, length) cyw_scan_queue(__LINE__, #type, #name, #length) int name
#define CYW_HCI_BUFFER(name)   cyw_scan_address(#name)
#else
#define CYW_CALL(type, name, ...)                                                                  \
    type name(__VA_ARGS__);                                                                        \
    __attribute__((used, section(".text.keep"))) type name(__VA_ARGS__)
#define CYW_SHARED(type, name)                                                                     \
    extern type name;                                                                              \
    __attribute__((used)) type name
#define CYW_QUEUE(type, name, length)                                                              \
    __attribute__((used)) struct {                                                                 \
        cyw_queue_t queue;                                                                         \
        type item[(length) + 1];                                                                   \
    } name
#define CYW_HCI_BUFFER(name)                                                                       \
    uint32_t name[CYW_HCI_BYTES / 4] __attribute__((used, aligned(16), section(".bss.keep")))
#endif

// CYW_HCI_BUFFER(name); reserves the packet buffer shared by the Bluetooth firmware and the host.
// The host passes its address, program_name, to cyw_btstack_init() or cyw_bt_firmware().

// ---- Library functions --------------------------------------------------------------------------

// Output is printed on the host by cyw_print_log(). Supports %d %i %u %x %X %p %c %s %f %%, width,
// precision, l and ll. Never blocks: the buffer holds 1020 characters, then the oldest are
// overwritten.
int printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
void *memcpy(void *to, const void *from, __SIZE_TYPE__ bytes);
void *memset(void *to, int value, __SIZE_TYPE__ bytes);

#ifdef CYW_WIFI
extern volatile cyw_box_t cyw_own_box;
extern volatile cyw_log_t cyw_own_log;
#define CYW_BOX               (&cyw_own_box)
#define CYW_LOG               (&cyw_own_log)
#define CYW_WIFI_RAM(address) ((void *)(uintptr_t)(address))
#elif defined CYW_BT
#define CYW_BOX               ((volatile cyw_box_t *)(CYW_BT_BOX_ADDR + CYW_BT_SEES))
#define CYW_LOG               ((volatile cyw_log_t *)(CYW_BT_LOG_ADDR + CYW_BT_SEES))
#define CYW_WIFI_RAM(address) ((void *)(uintptr_t)((address) + CYW_BT_SEES))
#else
#define CYW_BOX               ((volatile cyw_box_t *)CYW_BOX_ADDR)
#define CYW_LOG               ((volatile cyw_log_t *)CYW_LOG_ADDR)
// Converts a Wi-Fi RAM address for the current CPU, so that both CPUs can share data
#define CYW_WIFI_RAM(address) ((void *)(uintptr_t)(address))
#endif

// Register access by address. Names are in cyw/regs.h, descriptions in docs/registers.md.
#define REG8(address)  (*(volatile uint8_t *)(uintptr_t)(address))
#define REG16(address) (*(volatile uint16_t *)(uintptr_t)(address))
#define REG32(address) (*(volatile uint32_t *)(uintptr_t)(address))

// CPU cycle counter for short measurements; wraps after 44 s at 96 MHz
static inline uint32_t cyw_cycles(void) {
    return REG32(0xE0001004);
}

// Time since cyw_run(), including cyw_sleep(). Wraps after 71 minutes (us) or 49 days (ms). Loses
// time if code runs for more than 40 s without calling either function.
uint32_t cyw_time_us(void);
uint32_t cyw_time_ms(void);

// Returns true once every ms milliseconds. Use it in cyw_loop() instead of blocking:
//     static uint32_t timer;
//     if (cyw_every_ms(&timer, 250)) ...
bool cyw_every_ms(uint32_t *timer, uint32_t ms);

// Blocking delays
#ifdef CYW_WIFI
#define CYW_CYCLES_5US 408  // 81.6 MHz
#else
#define CYW_CYCLES_5US (CYW_BOX->mhz * 5)
#endif
static inline void cyw_wait_us(uint32_t us) {
    // Keep each interval within one turn of the counter even at 192 MHz.
    do {
        uint32_t start = cyw_cycles(), part = us > 20000000 ? 20000000 : us;
#ifdef CYW_WIFI
        uint32_t cycles = part * 81 + part * 3 / 5;  // 81.6 MHz
#else
        uint32_t cycles = part * CYW_BOX->mhz;
#endif
        while (cyw_cycles() - start < cycles) {
        }
        us -= part;
    } while (us);
}

static inline void cyw_wait_ms(uint32_t ms) {
    while (ms--)
        cyw_wait_us(1000);
}

// Calls handler every us microseconds, up to 20 s; us = 0 stops it. The handler runs in interrupt
// context and preempts cyw_loop() and host calls. Keep it short.
void cyw_timer(uint32_t us, void (*handler)(void));

#if !defined CYW_BT && !defined CYW_WIFI
// Resets the whole chip unless called again within ms milliseconds; 0 stops it. Call it in
// cyw_loop() with a time longer than the longest call from the host:
//     void cyw_loop(void) { cyw_watchdog(2000); ... }
// Works also after a crash, with interrupts disabled and while the CPU waits for a blocked bus. The
// reset stops the transmitter and both CPUs. The host then gets CYW_E_RESET and cyw_run() loads the
// program again. The crash report and unread output are lost: leave the watchdog off while debugging.
// The clock is a slow oscillator specified to +-30%, so allow for shorter times.
static inline void cyw_watchdog(uint32_t ms) {
    REG32(PMU_WATCHDOG) = ms * 34;
}
#endif

#ifndef CYW_BT
// Critical section for data shared with an interrupt handler. Keep it short: it disables all
// interrupts, including those of the Wi-Fi firmware.
//     uint32_t was = cyw_lock(); ...; cyw_unlock(was);
static inline uint32_t cyw_lock(void) {
    uint32_t was;
    __asm volatile("mrs %0, primask\n cpsid i" : "=r"(was)::"memory");
    return was;
}

static inline void cyw_unlock(uint32_t was) {
    __asm volatile("msr primask, %0" ::"r"(was) : "memory");
}
#endif

// Stops the CPU until the next interrupt, so cyw_timer() or cyw_irq() must be active. Host calls do
// not wake the CPU and are handled after that interrupt. In WIFI mode, host calls and packets do
// wake it.
static inline void cyw_sleep(void) {
    __asm volatile("dsb\n wfi");
}

// Sleeps until an interrupt makes the condition true:
//     cyw_sleep_until(packets > 0 || cyw_time_ms() - start > 500);
// On the Bluetooth CPU an interrupt between the check and the sleep can be missed, so use a
// periodic interrupt there, such as cyw_timer().
#ifdef CYW_BT
#define cyw_sleep_until(condition)                                                                 \
    while (!(condition))                                                                           \
    cyw_sleep()
#else
#define cyw_sleep_until(condition)                                                                 \
    for (bool cyw_go_on = true; cyw_go_on;) {                                                      \
        uint32_t cyw_was = cyw_lock();                                                             \
        cyw_go_on = !(condition);                                                                  \
        if (cyw_go_on)                                                                             \
            cyw_sleep();                                                                           \
        cyw_unlock(cyw_was);                                                                       \
    }

// Implementation of CYW_QUEUE(); interrupt-safe
typedef struct {
    uint32_t in, out, lost, unused;
} cyw_queue_t;
bool cyw_queue_push(cyw_queue_t *queue, uint32_t slots, uint32_t size, const void *item);
#define cyw_push(name, pointer)                                                                    \
    cyw_queue_push(&(name).queue, sizeof(name).item / sizeof *(name).item, sizeof *(name).item,    \
                   1 ? (pointer) : (name).item)
#endif

// Background copy of up to 131040 bytes, or 32760 if an address or the size is not a multiple of 4.
// Both CPUs share one controller, so assign channels 0 to 2 between them. Returns false for an
// invalid channel or size, a busy channel, or a Bluetooth CPU clock above 48 MHz, where the copy
// would hang. Cannot be used with the Bluetooth firmware.
//     cyw_dma_start(0, to, from, 64000);
//     ...
//     while (cyw_dma_busy(0)) {}
// On the Wi-Fi CPU, memcpy() is faster but occupies the CPU. Calling cyw_sleep() on the Bluetooth
// CPU makes DMA about 17 times slower.
bool cyw_dma_start(uint32_t channel, void *to, const void *from, uint32_t bytes);

#define CYW_DMA_CHANNELS         3
#ifdef CYW_BT
#define CYW_DMA_BASE             BT_DMA
#else
#define CYW_DMA_BASE             (BT_DMA + CYW_BT_WINDOW)
#endif
#define CYW_DMA_CHANNEL(channel) (CYW_DMA_BASE + 0x100 + 0x20 * (channel))

static inline bool cyw_dma_busy(uint32_t channel) {
    return REG32(CYW_DMA_CHANNEL(channel) + 0x10) & 1;
}

#ifndef CYW_BT
// The three chip pins used on a Pico W
enum {
    CYW_LED = 0,        // output: the LED on the board
    CYW_SMPS_MODE = 1,  // output: high = less ripple on 3.3 V, low = saves power
    CYW_USB_POWER = 2,  // input: high = the board is powered from USB
};

static inline void cyw_pin_connect(uint32_t pin) {  // selects the GPIO function; not set after reset
    REG32(CC_PIN_GROUP) = 0;
    REG32(CC_PIN_FUNCTION) = (REG32(CC_PIN_FUNCTION) & ~(0xfu << 4 * pin)) | 1u << 4 * pin;
}

static inline void cyw_pin_out(uint32_t pin, bool high) {
    cyw_pin_connect(pin);
    REG32(CC_GPIO_CONTROL) &= ~(1u << pin);  // the pin is driven by software
    REG32(CC_GPIO_OUT) = (REG32(CC_GPIO_OUT) & ~(1u << pin)) | (uint32_t)high << pin;
    REG32(CC_GPIO_OE) |= 1u << pin;
}

static inline bool cyw_pin_in(uint32_t pin) {
    cyw_pin_connect(pin);
    return REG32(CC_GPIO_IN) >> pin & 1;
}
#endif

#ifdef CYW_WIFI
// Optional callback for every received Ethernet frame, called before the frame is passed to the
// Pico. Return true to consume the frame. It runs in interrupt context of the firmware: copy what
// you need and process it in cyw_loop(). A crash in this function also stops Wi-Fi.
bool cyw_wifi_on_packet(const uint8_t *frame, uint32_t bytes) __attribute__((weak));

// Sends an Ethernet frame of up to 1514 bytes. The source address must be the MAC address of the
// Pico.
bool cyw_wifi_send_packet(const void *frame, uint32_t bytes);

// Number of stack bytes never used; helps choose STACK in cyw_add_program()
uint32_t cyw_stack_left(void);
#endif

#ifdef CYW_BT
// Hardware random number generator, enabled by the ROM. Not evaluated for cryptographic use.
static inline uint32_t cyw_bt_random(void) {
    return REG32(BT_RNG_DATA);
}
#endif

// ---- Advanced ----------------------------------------------------------------------------------

#ifndef CYW_WIFI
// Installs an interrupt handler: number 0 to 63 on the Bluetooth CPU, 0 to 31 on the Wi-Fi CPU. A
// handler of 0 disables the interrupt. The handler must clear the interrupt source in the
// peripheral.
void cyw_irq(uint32_t number, void (*handler)(void));
#endif

#ifdef CYW_BT
enum {  // known interrupts
    CYW_IRQ_DMA = 16,     // cyw_dma_start() finished; clear with REG32(BT_DMA_DONE_CLEAR) = 1 << channel
    CYW_IRQ_TIMER1 = 17,  // the library uses timer 1 in cyw_time_us() and timer 2 in cyw_timer()
    CYW_IRQ_TIMER2 = 18,
    CYW_IRQ_SHARED = 55,  // the Wi-Fi CPU changed a word at 0x650060 to 0x65006c; requires the mask of
                          // that word (0x650040 = its number, 0x650180) and bit 21 of 0x65001c
};
#elif !defined(CYW_WIFI)
enum {  // known interrupts, without the Wi-Fi firmware
    CYW_IRQ_CHIPCOMMON = 1,  // sources enabled in the mask at 0x18000024; also raised on 7 and 8
};
#endif

// Handles custom command numbers below 0x400, sent with cyw_call() on the host, see cyw/program.h
uint32_t cyw_command(uint32_t command, const uint32_t arg[4]);
// Called on a crash; frame[6] is the address of the faulting instruction. To resume, modify the
// frame and return true.
bool cyw_on_fault(uint32_t *frame);

#ifndef CYW_BT
// PHY and radio registers, accessed through an address and a data register. Call cyw_radio_start()
// first: an earlier access hangs the CPU until cyw_up().
static inline uint16_t phy_r(uint32_t reg) {
    REG16(MAC_PHY_ADDR) = reg;
    return REG16(MAC_PHY_DATA);
}

static inline void phy_w(uint32_t reg, uint32_t value) {
    REG32(MAC_PHY_ADDR) = reg | value << 16;
}

static inline void phy_m(uint32_t reg, uint32_t mask, uint32_t value) {
    phy_w(reg, (phy_r(reg) & ~mask) | (value & mask));
}

static inline uint16_t radio_r(uint32_t reg) {
    REG16(MAC_RADIO_ADDR) = reg;
    return REG16(MAC_RADIO_DATA);
}

static inline void radio_w(uint32_t reg, uint32_t value) {
    REG16(MAC_RADIO_ADDR) = reg;
    REG16(MAC_RADIO_DATA) = value;
}

static inline void radio_m(uint32_t reg, uint32_t mask, uint32_t value) {
    radio_w(reg, (radio_r(reg) & ~mask) | (value & mask));
}
#endif

// Calls a chip ROM function; names are in rom.h
#define CYW_ROM(function, ...) ((uint32_t (*)(uint32_t, ...))((function) | 1))(__VA_ARGS__)
