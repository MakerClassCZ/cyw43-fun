// Runs in the Wi-Fi CPU of the CYW43439. What you can use here is in chip/cyw_chip.h of cyw43-fun.
#include "cyw_chip.h"

static uint32_t half_ms = 250, timer;
static bool on;

void cyw_setup(void) {
    printf("hello from the chip, %lu MHz\n", CYW_BOX->mhz);
}

void cyw_loop(void) {
    if (cyw_every_ms(&timer, half_ms)) {
        on = !on;
        cyw_pin_out(CYW_LED, on);
    }
}

// main.c calls it as chip_blink()
CYW_CALL(void, blink, uint32_t ms) {
    half_ms = ms;
    printf("now %lu ms\n", ms);
}
