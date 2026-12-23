// Runs in the Pico. What you can use here is in include/cyw/host.h of cyw43-fun.
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "chip.h"  // made from chip.c

int main(void) {
    stdio_init_all();
    // while (!stdio_usb_connected()) sleep_ms(10);  // to wait for the terminal
    cyw_check(cyw_run(&chip));  // switches the chip on and starts chip.c, the LED blinks from now on
    for (uint32_t ms = 100;; ms = ms == 100 ? 500 : 100) {
        cyw_check(chip_blink(ms));
        cyw_print_log();
        sleep_ms(3000);
    }
}
