// Two Picos talk over the Bluetooth radio with packets of their own: no pairing, no Bluetooth
// stack, an address that no Bluetooth device listens to. Flash it to both, open the USB serial
// ports and type a line into one of them.
#include <stdio.h>
#include "pico/stdlib.h"
#include "cyw/bluetooth.h"

enum { MHZ = 2460, ADDRESS = 0x5a3c9617 };

int main(void) {
    stdio_init_all();
    cyw_check(cyw_up());
    cyw_check(cyw_bt_firmware(0x70000));
    cyw_check(cyw_bt_air_listen(MHZ, ADDRESS));
    char line[CYW_BT_AIR_MAX + 1], got[CYW_BT_AIR_MAX + 1];
    for (uint32_t n = 0;;) {
        int k = cyw_bt_air_recv(got, CYW_BT_AIR_MAX);
        if (k >= 0)
            printf("heard: %.*s\n", k, got);
        else if (k != CYW_E_TIMEOUT)
            cyw_check(k);
        int c = getchar_timeout_us(0);
        if (c < 0)
            continue;
        if (c != '\r' && c != '\n') {
            if (n < CYW_BT_AIR_MAX)
                line[n++] = c;
            continue;
        }
        if (!n)
            continue;
        cyw_check(cyw_bt_air_send(MHZ, ADDRESS, line, n));  // it goes out about 1600 times a second
        sleep_ms(50);
        cyw_check(cyw_bt_air_listen(MHZ, ADDRESS));
        printf("sent: %.*s\n", (int)n, line);
        n = 0;
    }
}
