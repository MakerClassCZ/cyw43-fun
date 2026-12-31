// Runs on the Wi-Fi CPU: holds the shared data and lights the LED while somebody is connected
#include "cyw_chip.h"
#include "shared.h"

CYW_SHARED(classic_shared_t, shared);

void cyw_loop(void) {
    static uint32_t led = ~0u;
    uint32_t now = *(volatile uint32_t *)&shared.connected;
    if (now != led) {
        led = now;
        cyw_pin_out(CYW_LED, led);
    }
}
