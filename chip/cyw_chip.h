// Chip side: include this in programs that run on one of the two processors inside the CYW43439.
//   Wi-Fi CPU:      Cortex-M3 at 96 MHz, 512 KB of RAM at address 0
//   Bluetooth CPU:  Cortex-M3 at 48 MHz, 128 KB of RAM at 0x200000 and 32 KB at 0xd8000
//                   (section .ram2)
// A program built with WIFI runs on the first one too, next to the normal Wi-Fi firmware: the CPU has
// about 82 MHz then, and all other work of the firmware goes first.
// There is no operating system and no malloc. string.h and math.h work, printf goes to the host.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cyw/box.h"
#include "cyw/error.h"
#include "cyw/regs.h"

// ---- What you write. All of it is optional. ----------------------------------------------------

void cyw_setup(void);  // runs once, before cyw_run() returns on the host
// Runs over and over. Calls from the host wait until it returns, and it waits while a call works. What
// has to go on meanwhile belongs into cyw_timer().
void cyw_loop(void);

// A function the host can call. In a program named chip,
//     CYW_CALL(uint32_t, add, uint32_t a, uint32_t b) { return a + b; }
// gives the host
//     int chip_add(uint32_t a, uint32_t b, uint32_t *result);
// Up to 4 arguments: integers up to 32 bits, bool, float, and structures or arrays, which are copied:
//     CYW_CALL(void, get, const question_t *q, answer_t *a)    // chip_get(&q, &a)
//     CYW_CALL(int, mean, const int16_t samples[256])          // chip_mean(samples, &result)
// const goes to the chip. Without const it comes back: write all of it. Both are only valid during the
// call. Put their types in a header for both sides and name it after HEADERS in cyw_add_program().
//
// A global variable the host can read and write while the program runs:
//     CYW_SHARED(uint32_t, count) = 5;     // chip_read_count(&n), chip_write_count(n)
//     CYW_SHARED(line_t, lines[8]);        // chip_read_lines(first, how_many, lines), chip_write_lines()
// Add volatile if a function waits for the host to change it.
//
// Results that the host collects when it has time, the oldest first:
//     CYW_QUEUE(line_t, lines, 8);         // up to 8 wait; chip_pop_lines(to, most), chip_lost_lines(&n)
//     cyw_push(lines, &line);              // copies it; false = full, this one is lost. Also in interrupts
//
// Structures, arrays, CYW_SHARED() and CYW_QUEUE() are not for BT: the host cannot safely reach that memory while
// the program runs. Let a program on the Wi-Fi CPU own the data, see CYW_WIFI_RAM().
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

// CYW_HCI_BUFFER(name); is room for the Bluetooth firmware to exchange packets with the host, which
// passes its address, program_name, to cyw_btstack_init() or cyw_bt_firmware().

// ---- What you can use. --------------------------------------------------------------------------

// Shows up on the host in cyw_print_log(). Knows %d %i %u %x %X %p %c %s %f %%, widths, precision,
// l and ll. Never waits: if the host does not read, the oldest text is lost after 1020 characters.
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
// The same byte of the Wi-Fi RAM for both CPUs: how the two share data
#define CYW_WIFI_RAM(address) ((void *)(uintptr_t)(address))
#endif

// Registers, by address. Names are in cyw/regs.h, what they do is in docs/registers.md.
#define REG8(address)  (*(volatile uint8_t *)(uintptr_t)(address))
#define REG16(address) (*(volatile uint16_t *)(uintptr_t)(address))
#define REG32(address) (*(volatile uint32_t *)(uintptr_t)(address))

// CPU cycles, for short measurements; wraps after 44 s at 96 MHz
static inline uint32_t cyw_cycles(void) {
    return REG32(0xE0001004);
}

// Time since cyw_run(), also during cyw_sleep(). It wraps after 71 minutes, or 49 days. A function
// that works longer than 40 s without a look at the time makes it lag behind.
uint32_t cyw_time_us(void);
uint32_t cyw_time_ms(void);

// True once every ms milliseconds. For cyw_loop(), so that it does not have to wait:
//     static uint32_t timer;
//     if (cyw_every_ms(&timer, 250)) ...
bool cyw_every_ms(uint32_t *timer, uint32_t ms);

// Waits, and does nothing else
#ifdef CYW_WIFI
#define CYW_CYCLES_5US 408  // 81.6 MHz
#else
#define CYW_CYCLES_5US (CYW_BOX->mhz * 5)
#endif
static inline void cyw_wait_us(uint32_t us) {
    uint32_t start = cyw_cycles(), cycles = us * CYW_CYCLES_5US / 5;
    while (cyw_cycles() - start < cycles) {
    }
}

static inline void cyw_wait_ms(uint32_t ms) {
    while (ms--)
        cyw_wait_us(1000);
}

// Calls handler every us microseconds, up to 20 s; us = 0 stops it. The handler interrupts
// cyw_loop() and the calls of the host. Keep it short: set a variable, start the next copy.
void cyw_timer(uint32_t us, void (*handler)(void));

#ifndef CYW_BT
// Around data that an interrupt uses too. Keep it short, all interrupts wait, Wi-Fi as well:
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

// Stops the CPU until the next interrupt, so it needs cyw_timer() or cyw_irq(). In cyw_loop(), calls
// of the host then wait until that interrupt. Next to the Wi-Fi firmware they end the sleep, and so
// does every packet.
static inline void cyw_sleep(void) {
    __asm volatile("dsb\n wfi");
}

// Sleeps until an interrupt has made the condition true:
//     cyw_sleep_until(packets > 0 || cyw_time_ms() - start > 500);
// On the Bluetooth CPU the interrupt can come between the look and the sleep, so there it needs one
// that comes again, like that of cyw_timer().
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

// For CYW_QUEUE(), also from interrupts
typedef struct {
    uint32_t in, out, lost, unused;
} cyw_queue_t;
bool cyw_queue_push(cyw_queue_t *queue, uint32_t slots, uint32_t size, const void *item);
#define cyw_push(name, pointer)                                                                    \
    cyw_queue_push(&(name).queue, sizeof(name).item / sizeof *(name).item, sizeof *(name).item,    \
                   1 ? (pointer) : (name).item)
#endif

// Copies while the CPU does something else, up to 131040 bytes, or 32760 if an address or the size
// is not a multiple of 4. Both CPUs can use it, but it is one device: share out channels 0 to 2.
// False = bad channel or size, the channel is busy, or the Bluetooth CPU runs faster than 48 MHz: then it
// would hang. Not together with the Bluetooth firmware.
//     cyw_dma_start(0, to, from, 64000);
//     ...
//     while (cyw_dma_busy(0)) {}
// memcpy() is faster on the Wi-Fi CPU, but it keeps the CPU busy. cyw_sleep() on the Bluetooth CPU
// makes the DMA about 17 times slower.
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
// The three pins of the chip that a Pico W uses
enum {
    CYW_LED = 0,        // output: the LED on the board
    CYW_SMPS_MODE = 1,  // output: high = less ripple on 3.3 V, low = saves power
    CYW_USB_POWER = 2,  // input: high = the board is powered from USB
};

static inline void cyw_pin_connect(uint32_t pin) {  // to the GPIO registers; after a reset it is not
    REG32(CC_PIN_GROUP) = 0;
    REG32(CC_PIN_FUNCTION) = (REG32(CC_PIN_FUNCTION) & ~(0xfu << 4 * pin)) | 1u << 4 * pin;
}

static inline void cyw_pin_out(uint32_t pin, bool high) {
    cyw_pin_connect(pin);
    REG32(CC_GPIO_CONTROL) &= ~(1u << pin);  // the pin belongs to the program
    REG32(CC_GPIO_OUT) = (REG32(CC_GPIO_OUT) & ~(1u << pin)) | (uint32_t)high << pin;
    REG32(CC_GPIO_OE) |= 1u << pin;
}

static inline bool cyw_pin_in(uint32_t pin) {
    cyw_pin_connect(pin);
    return REG32(CC_GPIO_IN) >> pin & 1;
}
#endif

#ifdef CYW_WIFI
// If you write this function, it gets every packet that Wi-Fi receives, before the Pico does: a whole
// Ethernet frame. Return true if it is yours, then the Pico does not see it. It runs in an interrupt
// of the firmware: be quick, copy what you need, and do the work in cyw_loop(). A crash in here also
// ends Wi-Fi, a crash elsewhere in the program does not.
bool cyw_wifi_on_packet(const uint8_t *frame, uint32_t bytes) __attribute__((weak));

// Sends an Ethernet frame, up to 1514 bytes. The sender has to be the address of the Pico.
bool cyw_wifi_send_packet(const void *frame, uint32_t bytes);

// Bytes of the stack that were never used, to find the right STACK in cyw_add_program()
uint32_t cyw_stack_left(void);
#endif

#ifdef CYW_BT
// Hardware random number generator, switched on by the ROM. Not checked for cryptography.
static inline uint32_t cyw_bt_random(void) {
    return REG32(BT_RNG_DATA);
}
#endif

// ---- For special needs. ------------------------------------------------------------------------

#ifndef CYW_WIFI
// Calls handler on an interrupt of this CPU, number 0 to 63 on the Bluetooth CPU and 0 to 31 on the
// Wi-Fi CPU; 0 instead of a handler switches it off.
// The handler has to clear the reason in the device, or it is called again and again.
void cyw_irq(uint32_t number, void (*handler)(void));
#endif

#ifdef CYW_BT
enum {  // the known ones
    CYW_IRQ_DMA = 16,     // end of cyw_dma_start(); clear with REG32(BT_DMA_DONE_CLEAR) = 1 << channel
    CYW_IRQ_TIMER1 = 17,  // the library uses timer 1 in cyw_time_us() and timer 2 in cyw_timer()
    CYW_IRQ_TIMER2 = 18,
    CYW_IRQ_SHARED = 55,  // a word written by the Wi-Fi CPU (0x650060 to 0x65006c) has changed; needs the
                          // mask of the word (0x650040 = its number, 0x650180) and bit 21 of 0x65001c
};
#elif !defined(CYW_WIFI)
enum {  // the known ones, without the Wi-Fi firmware
    CYW_IRQ_CHIPCOMMON = 1,  // what the mask at 0x18000024 lets through; the same comes on 7 and 8
};
#endif

// Commands with numbers of your own, below 0x400, sent with cyw_call() on the host, see
// cyw/program.h.
uint32_t cyw_command(uint32_t command, const uint32_t arg[4]);
// Called on a crash; frame[6] = where. Return true to go on, after you changed the frame.
bool cyw_on_fault(uint32_t *frame);

#ifndef CYW_BT
// PHY and radio registers: an address register and a data register each. They need
// cyw_radio_start() first. Before that an access stops the CPU for good; only cyw_up() helps.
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

// A function of the chip's ROM, names in rom.h
#define CYW_ROM(function, ...) ((uint32_t (*)(uint32_t, ...))((function) | 1))(__VA_ARGS__)
