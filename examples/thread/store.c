// Where OpenThread keeps its settings: two sectors near the end of the flash. OpenThread changes
// between them, so that one is complete when the power is lost.
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include <openthread/platform/flash.h>

#define IN_USE 0xbe5cc5eeu  // OpenThread's mark at the start of a sector

// The last sector stays free: on the RP2350 a UF2 file may write there (RP2350-E10)
#define PLACE(swap) (PICO_FLASH_SIZE_BYTES - (3 - (swap)) * FLASH_SECTOR_SIZE)

void otPlatFlashInit(otInstance *i) {}

uint32_t otPlatFlashGetSwapSize(otInstance *i) {
    return FLASH_SECTOR_SIZE;
}

// No interrupts, as their code is in the flash too. The second core must not run
void otPlatFlashErase(otInstance *i, uint8_t swap) {
    uint32_t was = save_and_disable_interrupts();
    flash_range_erase(PLACE(swap), FLASH_SECTOR_SIZE);
    restore_interrupts(was);
}

void otPlatFlashRead(otInstance *i, uint8_t swap, uint32_t at, void *to, uint32_t n) {
    memcpy(to, (const uint8_t *)XIP_BASE + PLACE(swap) + at, n);
}

void otPlatFlashWrite(otInstance *i, uint8_t swap, uint32_t at, const void *from, uint32_t n) {
    static uint8_t page[FLASH_PAGE_SIZE];
    const uint8_t *data = from;
    while (n) {
        uint32_t in = at % FLASH_PAGE_SIZE, k = FLASH_PAGE_SIZE - in;
        if (k > n)
            k = n;
        memset(page, 0xff, sizeof page);  // ones change nothing
        memcpy(page + in, data, k);
        uint32_t was = save_and_disable_interrupts();
        flash_range_program(PLACE(swap) + at - in, page, FLASH_PAGE_SIZE);
        restore_interrupts(was);
        data += k, at += k, n -= k;
    }
    // "factoryreset" empties the first sector only, and an old key may be in the second. When
    // OpenThread changes sectors, it fills the new one before this mark. So nothing after the mark
    // means that all is to be forgotten
    uint32_t start[2];
    otPlatFlashRead(i, 0, 0, start, sizeof start);
    if (swap == 0 && at == 4 && start[0] == IN_USE && start[1] == ~0u)
        otPlatFlashErase(i, 1);
}
