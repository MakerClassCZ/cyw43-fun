// Runs in the Wi-Fi CPU: goes round the 13 Wi-Fi channels and keeps the strongest signal of each,
// while the Pico does Bluetooth.
#include "cyw_radio.h"

CYW_SHARED(uint32_t, level[14]);  // [1] to [13]
CYW_HCI_BUFFER(hci);              // the Pico passes its address, survey_hci, to BTstack

static uint32_t channel, timer;
static int failed;

void cyw_setup(void) {
    failed = cyw_radio_start();
    if (failed)
        return;
    cyw_radio_gain(28);
    cyw_radio_antenna(false);
}

void cyw_loop(void) {
    if (failed || !cyw_every_ms(&timer, 20))
        return;
    uint32_t top = 0;
    channel = channel % 13 + 1;
    cyw_radio_tune(2407 + 5 * channel);
    cyw_radio_antenna(true);  // for 2 ms; Bluetooth repeats what it lost
    for (int i = 0; i < 20; i++) {
        uint32_t power = cyw_radio_level(2000);
        if (power > top)
            top = power;
    }
    cyw_radio_antenna(false);
    level[channel] = top;
}
