#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "chip.h"  // made from chip.c by cyw_add_program(chip ...)

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&chip));
    for (uint32_t ms = 100;; ms = ms == 100 ? 500 : 100) {
        uint32_t changes, first[2];
        cyw_check(chip_blink(ms, &changes));
        sleep_ms(4000);
        cyw_check(chip_read_history(0, 2, first));
        printf("%lu changes, the first two %lu us apart\n", changes, (first[1] - first[0]) / 96);
        cyw_print_log();
    }
}
