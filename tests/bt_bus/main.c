// Passive BLE reception on one board. No advertisers are needed. Open USB serial to run.
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/bluetooth.h"

// One maximum-size DMA read, starting four bytes before a 32 KB window boundary.
enum { RAM = 0x47ffc };
static uint32_t data[400], got[400];

static bool ram(unsigned n) {
    switch (n % 4) {
    case 0:
        cyw_read(RAM, got, sizeof got);
        return !memcmp(got, data, sizeof data);
    case 1:
        return cyw_r16(RAM) == (uint16_t)data[0];
    case 2:
        return cyw_r32(RAM) == data[0];
    default:
        data[0] += 0x10001;
        cyw_w32(RAM, data[0]);  // checked by the next block read
        return true;
    }
}

static int listen(unsigned mhz, bool mixed, unsigned *reads) {
    int e = cyw_bt_adv_listen(mhz);
    if (e)
        return e;
    // At 50 MHz the old 16-byte delay usually failed after about 160 ms on Pico 2 W.
    for (uint32_t t = time_us_32(); time_us_32() - t < (mixed ? 50000 : 1000000);) {
        struct cyw_bt_adv a;
        e = cyw_bt_adv_recv(&a);
        if (e && e != CYW_E_TIMEOUT)
            return e;
        if (mixed) {
            bool good = ram(*reads);
            e = cyw_bus_error();
            if (e || !good)
                return e ? e : CYW_E_BUS;
        }
        (*reads)++;
    }
    return CYW_OK;
}

int main(void) {
    stdio_init_all();
    while (!stdio_usb_connected())
        sleep_ms(10);
    sleep_ms(300);
    for (unsigned i = 0; i < count_of(data); i++)
        data[i] = 0x1234abcd + i * 0x10001;
    static const unsigned channel[] = {2402, 2426, 2480};
    unsigned failed = 0;
    for (unsigned run = 0; run < count_of(channel); run++) {
        unsigned steady = 0, mixed = 0;
        int e = cyw_up();
        if (!e)
            e = cyw_bt_firmware(0x70000);
        if (!e) {
            cyw_write(RAM, data, sizeof data);
            e = cyw_bus_error();
        }
        if (!e)
            e = listen(channel[run], false, &steady);
        for (unsigned i = 0; !e && i < 60; i++)
            e = listen(channel[(run + i + 1) % count_of(channel)], true, &mixed);
        if (!e && run + 1 == count_of(channel))  // otherwise restart with the receiver still running
            e = cyw_bt_air_stop();
        printf("run %u: %u BLE reads, %u with RAM, %s\n", run + 1, steady, mixed, cyw_strerror(e));
        failed += e != CYW_OK;
    }
    cyw_down();
    printf("BT bus %s\n", failed ? "FAILED" : "OK");
    for (;;)
        sleep_ms(100);
}
