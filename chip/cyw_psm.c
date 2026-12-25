// SPDX-License-Identifier: MIT
#include "cyw_psm.h"

enum {
    STOPPED = 0x04000400 | MAC_CONTROL_SHARED_M,
    PROGRAM = 0,  // memories behind MAC_MEM_ADDR; the address counts 32-bit words
    SHARED = 1 << 16,
    NEXT_WRITE = 1 << 24,  // goes on by itself
    NEXT_READ = 1 << 25,
    MOST = 8192 * 8,
    REST = 1,  // values of ASK
    RESTS = 2
};

static bool runs, loaded;

static void point(uint32_t what) {
    REG32(MAC_MEM_ADDR) = what;
    (void)REG32(MAC_MEM_ADDR);
}

static volatile uint16_t *word(uint32_t at) {
    at %= CYW_PSM_SHARED;
    point(SHARED | at / 2);
    return &REG16(MAC_MEM_DATA + at % 2 * 2);
}

uint32_t cyw_psm_report(void) {
    return loaded ? REG16(MAC_PSM_REPORT) : 0;  // before the radio starts the read would hang
}

void cyw_psm_put(uint32_t at, uint32_t value) {
    *word(at) = value;
}

uint32_t cyw_psm_get(uint32_t at) {
    return *word(at);
}

void cyw_psm_write(uint32_t at, uint32_t n, const uint16_t *from) {
    if (n && at % 2)
        cyw_psm_put(at++, *from++), n--;
    if (n > 1)
        point(NEXT_WRITE | SHARED | at % CYW_PSM_SHARED / 2);
    for (; n > 1; n -= 2, at += 2, from += 2)
        REG32(MAC_MEM_DATA) = from[0] | (uint32_t)from[1] << 16;
    if (n)
        cyw_psm_put(at, *from);
}

void cyw_psm_read(uint32_t at, uint32_t n, uint16_t *to) {
    if (n && at % 2)
        *to++ = cyw_psm_get(at++), n--;
    if (n > 1)
        point(NEXT_READ | SHARED | at % CYW_PSM_SHARED / 2);
    for (; n > 1; n -= 2, at += 2, to += 2) {
        uint32_t v = REG32(MAC_MEM_DATA);
        to[0] = v, to[1] = v >> 16;
    }
    if (n)
        *to = cyw_psm_get(at);
}

bool cyw_psm_pause(void) {
    if (!runs)
        return true;
    if (REG16(MAC_PSM_ASK) != RESTS)
        REG16(MAC_PSM_ASK) = REST;
    for (int i = 0; i < 500; i++) {
        if (REG16(MAC_PSM_ASK) == RESTS)
            return true;
        cyw_wait_us(2);
    }
    return false;
}

void cyw_psm_resume(void) {
    if (!runs)
        return;
    do {  // twice if it began to rest only now
        REG16(MAC_PSM_ASK) = 0;
        cyw_wait_us(1);
    } while (REG16(MAC_PSM_ASK) == RESTS);
}

void cyw_psm_stop(void) {
    if (!loaded)  // as above
        return;
    cyw_psm_pause();
    REG32(MAC_CONTROL) = STOPPED;
    runs = false;
}

int cyw_psm_load(const uint32_t *program, uint32_t bytes) {
    if (REG32(MAC_WRAP + AI_RESETCTRL) & 1)
        return CYW_E_RADIO;
    if (bytes > MOST)
        return CYW_E_TOO_BIG;
    loaded = true;
    cyw_psm_stop();
    point(NEXT_WRITE | PROGRAM);
    for (uint32_t i = 0; i < bytes / 4; i++)
        REG32(MAC_MEM_DATA) = program[i];
    point(NEXT_READ | PROGRAM);
    for (uint32_t i = 0; i < bytes / 4; i++)
        if (REG32(MAC_MEM_DATA) != program[i])
            return CYW_E_RADIO;
    point(NEXT_WRITE | SHARED);
    for (uint32_t i = 0; i < CYW_PSM_SHARED / 2; i++)
        REG32(MAC_MEM_DATA) = 0;
    return CYW_OK;
}

void cyw_psm_start(void) {
    if (runs)
        cyw_psm_stop();
    REG16(MAC_PSM_ASK) = 0;
    REG16(MAC_PSM_REPORT) = 0;
    REG32(MAC_CONTROL) = STOPPED | MAC_CONTROL_FROM_START_M | MAC_CONTROL_RUN_M;
    REG32(MAC_CONTROL) = STOPPED | MAC_CONTROL_RUN_M;
    runs = true;
}
