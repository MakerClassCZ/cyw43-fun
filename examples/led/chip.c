// Runs in the Wi-Fi CPU of the chip: blinks the LED of the Pico W, which hangs on that chip,
// without any help from the Pico.
#include "cyw_chip.h"

CYW_SHARED(uint32_t, history[256]);  // when it changed, in CPU cycles; the host has chip_read_history()

static uint32_t half_ms = 250, timer, changes;
static bool on;

void cyw_loop(void) {
    if (!cyw_every_ms(&timer, half_ms))
        return;
    on = !on;
    cyw_pin_out(CYW_LED, on);
    history[changes++ % 256] = cyw_cycles();
}

// The host calls it as chip_blink(). Returns how many times the LED has changed so far.
CYW_CALL(uint32_t, blink, uint32_t ms) {
    printf("half a period was %lu ms, now %lu ms\n", half_ms, ms);
    half_ms = ms;
    return changes;
}
