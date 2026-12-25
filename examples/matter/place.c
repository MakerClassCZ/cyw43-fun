// Where matter-c keeps its fabrics: one block of up to 32 KB, two places in the flash. The new one is
// written first and its head last, so the old one stays until the new one is complete.
#include "place.h"
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"

enum { SLOT = 9 * FLASH_SECTOR_SIZE, BOTH = 2 * SLOT, MAGIC = 0x4d43796du };
// Below the settings of OpenThread, see ../thread/store.c
#define PLACE(i) (PICO_FLASH_SIZE_BYTES - 5 * FLASH_SECTOR_SIZE - BOTH + (i) * SLOT)
typedef struct {
    uint32_t magic, number, size, sum;
} head_t;

static const head_t *head(int i) { return (const head_t *)(XIP_BASE + PLACE(i)); }
static const uint8_t *data(int i) { return (const uint8_t *)head(i) + FLASH_PAGE_SIZE; }

static uint32_t sum(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u;
    while (n--)
        h = (h ^ *p++) * 16777619u;
    return h;
}

static int newest(void) {
    int best = -1;
    for (int i = 0; i < 2; i++) {
        const head_t *h = head(i);
        if (h->magic != MAGIC || h->size > SLOT - FLASH_PAGE_SIZE || sum(data(i), h->size) != h->sum)
            continue;
        if (best < 0 || h->number > head(best)->number)
            best = i;
    }
    return best;
}

static void erase(uint32_t at) {
    uint32_t was = save_and_disable_interrupts();
    flash_range_erase(at, FLASH_SECTOR_SIZE);
    restore_interrupts(was);
}

static void page(uint32_t at, const void *from, uint32_t n) {
    static uint8_t p[FLASH_PAGE_SIZE];
    memset(p, 0xff, sizeof p);
    memcpy(p, from, n);
    uint32_t was = save_and_disable_interrupts();
    flash_range_program(at, p, FLASH_PAGE_SIZE);
    restore_interrupts(was);
}

static Matter_Result_T read(void *user, uint8_t *to, size_t room, size_t *n) {
    int i = newest();
    if (i < 0)
        return MATTER_OFFLINE;
    if (head(i)->size > room)
        return MATTER_LIMIT_REACHED;
    *n = head(i)->size;
    memcpy(to, data(i), *n);
    return MATTER_OK;
}

static Matter_Result_T replace(void *user, const uint8_t *from, size_t n) {
    if (n > SLOT - FLASH_PAGE_SIZE)
        return MATTER_LIMIT_REACHED;
    int was = newest(), i = was == 0;
    head_t h = {MAGIC, was < 0 ? 1 : head(was)->number + 1, n, sum(from, n)};
    for (uint32_t at = 0; at < FLASH_PAGE_SIZE + n; at += FLASH_SECTOR_SIZE)
        erase(PLACE(i) + at);
    for (uint32_t at = 0; at < n; at += FLASH_PAGE_SIZE)
        page(PLACE(i) + FLASH_PAGE_SIZE + at, from + at, n - at < FLASH_PAGE_SIZE ? n - at : FLASH_PAGE_SIZE);
    if (sum(data(i), n) != h.sum)
        return MATTER_PORT_ERROR;
    page(PLACE(i), &h, sizeof h);
    return newest() == i ? MATTER_OK : MATTER_PORT_ERROR;
}

Matter_Store_Blob_Port_T place_port(void) { return (Matter_Store_Blob_Port_T){NULL, read, replace}; }

void place_forget(void) {  // all of it: the keys are in the data, not in the heads
    for (uint32_t at = 0; at < BOTH; at += FLASH_SECTOR_SIZE)
        erase(PLACE(0) + at);
}

uint32_t place_used(void) { return newest() < 0 ? 0 : head(newest())->size; }
