// Runs on the Wi-Fi CPU: the LED and the temperature sensor of the chip
#include "cyw_chip.h"
#include "cyw_radio.h"
#include "shared.h"

CYW_SHARED(ble_shared_t, shared);

CYW_CALL(void, set_led, bool on) {
    shared.led = on;
}

void cyw_setup(void) {
    cyw_radio_start();  // for the sensor
    cyw_radio_antenna(false);
    shared.temperature = cyw_radio_temperature();
}

void cyw_loop(void) {
    static uint32_t timer, led = ~0u;
    uint32_t now = *(volatile uint32_t *)&shared.led;
    if (now != led) {
        led = now;
        cyw_pin_out(CYW_LED, led);
    }
    if (cyw_every_ms(&timer, 1000))
        shared.temperature = cyw_radio_temperature();
}
