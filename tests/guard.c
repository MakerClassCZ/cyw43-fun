// Test builds only (cmake -DCYW_GUARD=1): after a crash or 4 s without timer interrupts the board
// restarts into its USB bootloader-friendly idle. A stuck main loop alone does not reset it.
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"
#include "hardware/exception.h"
#define MARK 0x6A4D0001u

static void __attribute__((used)) crashed(uint32_t *f) {
    watchdog_hw->scratch[0] = MARK;
    watchdog_hw->scratch[1] = f[6];
    watchdog_hw->scratch[2] = f[5];
    watchdog_reboot(0, 0, 1);
    for (;;) {
    }
}

static void __attribute__((naked)) hard(void) {
    __asm volatile("mrs r0, msp\n ldr r1, =crashed\n bx r1\n .ltorg");
}
static struct repeating_timer tm;

static bool tick(struct repeating_timer *t) {
    watchdog_update();
    return true;
}

static void __attribute__((constructor)) boot(void) {
    uint32_t m = watchdog_hw->scratch[0], pc = watchdog_hw->scratch[1],
             lr = watchdog_hw->scratch[2];
    watchdog_hw->scratch[0] = 0;
    if (m == MARK || watchdog_enable_caused_reboot()) {
        stdio_init_all();
        for (;;) {
            printf("CRASHED mark %d pc %08lx lr %08lx\n", m == MARK, pc, lr);
            sleep_ms(500);
            if (getchar_timeout_us(0) == 'B')
                reset_usb_boot(0, 0);
        }
    }
    exception_set_exclusive_handler(HARDFAULT_EXCEPTION, hard);
    watchdog_enable(4000, true);
    add_repeating_timer_ms(500, tick, NULL, &tm);
}
