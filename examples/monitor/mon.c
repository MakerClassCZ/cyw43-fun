// Runs in the Wi-Fi chip and does what python/cyw.py asks for: registers of all kinds, ROM
// functions, radio, samples.
#include "cyw_radio.h"
#include "mon_cmd.h"
CYW_SHARED(mon_op_t, ops[MON_OPS]);
CYW_SHARED(uint32_t, samples[MON_SAMPLES]);
_Static_assert((int)MON_SAMPLES == CYW_RADIO_RING, "the whole ring");
static volatile uint32_t faults;
uint32_t cyw_rom_hash(void);

// The PC may look at address 0, so no watchpoint there
void cyw_setup(void) {
    REG32(0xE0001028) = 0;
}

// An address nobody answers: read as 0xDEADDEAD, go on after the instruction
bool cyw_on_fault(uint32_t *f) {
    faults++;
    REG32(0xE000ED28) = ~0u;
    REG32(0xE000ED2C) = ~0u;
    f[0] = 0xDEADDEAD;
    f[6] += *(uint16_t *)f[6] >= 0xE800 ? 4 : 2;
    return true;
}

// The value goes through r0, so that the fault handler can replace it; dsb makes a failed write
// report here and not later.
__attribute__((naked, noinline)) static uint32_t load32(uint32_t a) {
    __asm volatile("ldr r0,[r0]\n nop\n bx lr");
}

__attribute__((naked, noinline)) static uint32_t load16(uint32_t a) {
    __asm volatile("ldrh r0,[r0]\n nop\n bx lr");
}

__attribute__((naked, noinline)) static void store32(uint32_t a, uint32_t v) {
    __asm volatile("str r1,[r0]\n dsb\n nop\n bx lr");
}

__attribute__((naked, noinline)) static void store16(uint32_t a, uint32_t v) {
    __asm volatile("strh r1,[r0]\n dsb\n nop\n bx lr");
}

static uint32_t phy_get(uint32_t r) {
    store16(MAC_PHY_ADDR, r);
    return load16(MAC_PHY_DATA);
}

uint32_t cyw_command(uint32_t cmd, const uint32_t a[4]) {
    switch (cmd) {
    case MON_RUN:
        faults = 0;
        for (uint32_t i = 0; i < a[0] && i < MON_OPS; i++) {
            uint32_t r = ops[i].address, v = ops[i].value;
            CYW_BOX->user[0] = i;  // where it is, if the bus stops
            switch (ops[i].op) {
            case OP_R32:
                v = load32(r);
                break;
            case OP_W32:
                store32(r, v);
                break;
            case OP_R16:
                v = load16(r);
                break;
            case OP_W16:
                store16(r, v);
                break;
            case OP_PHY_R:
                v = phy_get(r);
                break;
            case OP_PHY_W:
                store32(MAC_PHY_ADDR, r | v << 16);
                break;
            case OP_PHY_M:
                store32(MAC_PHY_ADDR, r | ((phy_get(r) & ~(v >> 16)) | (v & 0xffff & v >> 16))
                                              << 16);
                break;
            case OP_RADIO_R:
                store16(MAC_RADIO_ADDR, r);
                v = load16(MAC_RADIO_DATA);
                break;
            case OP_RADIO_W:
                store16(MAC_RADIO_ADDR, r);
                store16(MAC_RADIO_DATA, v);
                break;
            case OP_US:
                cyw_wait_us(v);
                break;
            }
            ops[i].value = v;
        }
        return faults;
    case MON_RADIO:
        return cyw_radio_start();
    case MON_TUNE:
        return cyw_radio_tune_hz(a[0]);
    case MON_GAIN:
        if (a[0] >= 100)  // 100 to 107: with the narrow filter
            cyw_radio_gain_narrow(a[0] - 100);
        else if (a[0] > CYW_RADIO_GAIN_MAX)
            cyw_radio_gain_auto();
        else
            cyw_radio_gain(a[0]);
        return 0;
    case MON_POWER:
        return cyw_radio_level(a[0]);
    case MON_CAPTURE: {  // event, samples after it, timeout in us; oldest first into samples[]
        uint32_t t = cyw_cycles(), n = (a[0] ? a[2] : 425) * CYW_BOX->mhz;
        bool late = false;
        cyw_radio_capture(a[0], a[1]);
        while (!late && (!a[0] || cyw_radio_capture_busy()))
            late = cyw_cycles() - t > n;
        cyw_radio_capture_stop();
        cyw_radio_samples(cyw_radio_capture_oldest(), CYW_RADIO_RING, samples);
        return late && a[0];
    }
    case MON_CALL: {
        const uint32_t *p = (const uint32_t *)ops;
        return ((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))(
            a[0] | 1))(p[0], p[1], p[2], p[3], p[4], p[5]);
    }
    case MON_PHY:
        return (uint32_t)cyw_phy;
    case MON_TEMPERATURE:
        return cyw_radio_temperature();
    case MON_HASH:
        return cyw_rom_hash();
    }
    return ~0u;
}
