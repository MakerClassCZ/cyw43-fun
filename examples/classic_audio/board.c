// Runs on the Wi-Fi CPU: holds the shared data and switches the LED
#include "cyw_chip.h"
#include "shared.h"

CYW_SHARED(link_t, shared);

void cyw_loop(void) {
    static uint32_t led = ~0u;
    uint32_t now = *(volatile uint32_t *)&shared.led;
    if (now != led) {
        led = now;
        cyw_pin_out(CYW_LED, led);
    }
}
