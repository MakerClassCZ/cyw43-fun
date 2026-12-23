// One source, built twice: for the Wi-Fi CPU and for the Bluetooth CPU of the chip.
#include "cyw_chip.h"

#ifndef CYW_BT
CYW_SHARED(uint32_t, shared[1000]);  // the Bluetooth CPU sees it too, the Pico passes its address, wifi_shared
#endif

CYW_CALL(uint32_t, primes, uint32_t from, uint32_t to) {
    uint32_t count = 0;
    for (uint32_t x = from | 1; x < to; x += 2) {
        uint32_t d = 3;
        while (d * d <= x && x % d)
            d += 2;
        count += d * d > x;
    }
    return count;
}

CYW_CALL(void, fill, uint32_t address, uint32_t words) {
    volatile uint32_t *shared = CYW_WIFI_RAM(address);
    for (uint32_t i = 0; i < words; i++)
        shared[i] = i * 3 + 1;
}

CYW_CALL(uint32_t, sum, uint32_t address, uint32_t words) {
    volatile uint32_t *shared = CYW_WIFI_RAM(address);
    uint32_t sum = 0;
    for (uint32_t i = 0; i < words; i++)
        sum += shared[i];
    return sum;
}

#ifdef CYW_BT
CYW_CALL(uint32_t, random) {
    return cyw_bt_random();
}
#endif
