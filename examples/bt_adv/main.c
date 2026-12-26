// A small Bluetooth LE beacon and scanner without a Bluetooth stack. A phone (nRF Connect) or a PC
// sees "cyw43-fun"; the USB serial port lists the advertisements heard around.
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/bluetooth.h"

static const uint16_t channel[3] = {2402, 2426, 2480};
static const uint8_t address[6] = {0xc4, 0x0d, 0xf0, 0x43, 0x43, 0x11};
// Flags: LE only, can be found; then the complete name
static const char data[] = "\x02\x01\x06\x0a\x09"
                           "cyw43-fun";

static void print(uint32_t mhz, const struct cyw_bt_adv *a) {
    printf("%lu kind %d ", (unsigned long)mhz, a->kind);
    for (int i = 0; i < 6; i++)
        printf(i ? ":%02x" : "%02x", a->address[i]);
    for (int i = 0; i + 1 < a->len && a->data[i]; i += a->data[i] + 1)
        if ((a->data[i + 1] | 1) == 9 && i + a->data[i] < a->len)  // a name, short or complete
            printf(" %.*s", a->data[i] - 1, (const char *)a->data + i + 2);
    printf("\n");
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_up());
    cyw_check(cyw_bt_firmware(0x70000));
    for (;;)
        for (int i = 0; i < 3;
             i++) {  // the beacon on all three channels, then 0.2 s on one of them
            for (int k = 0; k < 3; k++) {
                cyw_check(cyw_bt_adv_send(channel[k], address, data, sizeof data - 1));
                sleep_ms(2);
                cyw_check(cyw_bt_air_stop());
            }
            cyw_check(cyw_bt_adv_listen(channel[i]));
            for (uint32_t t = time_us_32(); time_us_32() - t < 200000;) {
                struct cyw_bt_adv a;
                int e = cyw_bt_adv_recv(&a);
                if (!e)
                    print(channel[i], &a);
                else if (e != CYW_E_TIMEOUT)
                    cyw_check(e);
            }
        }
}
