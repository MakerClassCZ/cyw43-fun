// SPDX-License-Identifier: MIT
// Sits at the end of the start of the Wi-Fi firmware, in place of the jump to its idle loop. The firmware does all its
// work in interrupts, so a program called from here gets the time that Wi-Fi leaves over.
#include "firmware.h"
#define BOX ((volatile fw_mailbox_t *)FW_MAILBOX)

__attribute__((section(".entry"), noreturn, used)) void loader(uint32_t arg) {
    if (*(volatile uint8_t *)0x3c3)  // the same four calls as in the ROM at 0x80b4f4
        FW_FUNCTION(void, 0x80dcf4, uint32_t)(arg);
    FW_FUNCTION(void, 0x80bb04, uint32_t)(0);
    FW_FUNCTION(void, 0x80baf0, uint32_t)(0);
    FW_FUNCTION(void, 0x80baf4, uint32_t)(arg);
    // Watchpoints 1 to 3 only make the firmware crash if code runs in 0x38000 to 0x4ffff, where programs go
    for (int i = 1; i < 4; i++)
        *(volatile uint32_t *)(0xe0001028 + 16 * i) = 0;
    BOX->magic = FW_LOADER_ON;
    for (;;) {
        uint32_t seq = BOX->seq;
        if (seq == BOX->done) {
            __asm volatile("wfi");
            continue;
        }
        uint32_t what = BOX->what, a = BOX->arg, r = 0;
        if (what == FW_CALL)
            r = ((uint32_t (*)(void))(a | 1))();
        else {
            __asm volatile("cpsid i");  // the interrupts use the heap too
            if (what == FW_MALLOC)
                r = (uint32_t)fw_malloc(a);
            else if (what == FW_FREE)
                fw_free(a);
            __asm volatile("cpsie i");
        }
        BOX->result = r;
        __asm volatile("dmb");
        BOX->done = seq;
    }
}
