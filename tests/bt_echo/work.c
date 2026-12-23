#include "cyw_chip.h"

uint32_t before[3] = {1};  // shifts the buffer to an odd place
CYW_HCI_BUFFER(hci);

CYW_CALL(uint32_t, primes, uint32_t to) {
    uint32_t n = 0;
    for (uint32_t x = 3; x < to; x += 2) {
        uint32_t d = 3;
        while (d * d <= x && x % d)
            d += 2;
        n += d * d > x;
    }
    return n + before[0];  // and the 2
}
