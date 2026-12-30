// SPDX-License-Identifier: MIT AND BSD-3-Clause
// gSPI bus and chip start without the Wi-Fi driver. The bus is described in the CYW43439 datasheet
// (gSPI); the PIO program comes from pico-sdk, and the order of the PIO setup follows its
// cyw43_bus_pio_spi.c (BSD-3-Clause, Raspberry Pi).
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "cyw43_bus_pio_spi.pio.h"
#include "cyw/host.h"
#include "cyw/regs.h"
#include "private.h"

#ifndef CYW_PIN_ON
#define CYW_PIN_ON   23
#define CYW_PIN_DATA 24
#define CYW_PIN_CS   25
#define CYW_PIN_CLK  29
#endif
#ifndef CYW_POWER_MS
#define CYW_POWER_MS 50  // from power to the first bus access; the chip answers after about 20
#endif
#ifndef CYW_PIO_DIV
#define CYW_PIO_DIV 2  // bus clock = system clock / (2 * CYW_PIO_DIV)
#endif

enum { F0, F1 };  // bus functions: the bus itself, the inside of the chip

enum { BUS_ERRORS = 0x99 };  // data not ready, command, data, write too fast; writing 1 clears them

enum { PAD = 4 };  // words between a read command and its data on F1

static PIO pio;
static uint sm, off;
static int ch_tx = -1, ch_rx = -1;
static uint32_t window, clock_mhz = 96, chip_id, pause;
static uint32_t buf[1 + PAD + 16];

// memcpy() may be in flash
static inline void copy(void *to, const void *from, size_t n) {
    uint8_t *t = to;
    const uint8_t *f = from;
    if (!(((uintptr_t)t | (uintptr_t)f) & 3))
        for (; n >= 4; n -= 4, t += 4, f += 4) {
            *(uint32_t *)t = *(const uint32_t *)f;
            __compiler_memory_barrier();  // else the compiler calls memcpy()
        }
    while (n--) {
        *t++ = *f++;
        __compiler_memory_barrier();
    }
}

static void bus_free(void) {
    if (!pio)
        return;
    pio_remove_program_and_unclaim_sm(&spi_gap01_sample0_program, pio, sm, off);
    pio = NULL;
    if (ch_tx >= 0) {
        dma_channel_cleanup(ch_tx);
        dma_channel_unclaim(ch_tx);
    }
    if (ch_rx >= 0) {
        dma_channel_cleanup(ch_rx);
        dma_channel_unclaim(ch_rx);
    }
    ch_tx = ch_rx = -1;
}

static int bus_claim(void) {
    if (!pio_claim_free_sm_and_add_program_for_gpio_range(&spi_gap01_sample0_program, &pio, &sm,
                                                          &off, CYW_PIN_DATA,
                                                          CYW_PIN_CLK - CYW_PIN_DATA + 1, true)) {
        pio = NULL;
        return CYW_E_PIO;
    }
    ch_tx = dma_claim_unused_channel(false);
    ch_rx = dma_claim_unused_channel(false);
    if (ch_tx < 0 || ch_rx < 0) {
        bus_free();
        return CYW_E_PIO;
    }
    pio_sm_config c = spi_gap01_sample0_program_get_default_config(off);
    sm_config_set_clkdiv_int_frac8(&c, CYW_PIO_DIV, 0);
    sm_config_set_out_pins(&c, CYW_PIN_DATA, 1);
    sm_config_set_in_pins(&c, CYW_PIN_DATA);
    sm_config_set_set_pins(&c, CYW_PIN_DATA, 1);
    sm_config_set_sideset_pins(&c, CYW_PIN_CLK);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_out_shift(&c, false, true, 32);
    gpio_set_drive_strength(CYW_PIN_CLK, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_slew_rate(CYW_PIN_CLK, GPIO_SLEW_RATE_FAST);
    pio_set_input_sync_bypass_with_mask64(pio, 1ull << CYW_PIN_DATA, 1ull << CYW_PIN_DATA);
    pio_sm_set_config(pio, sm, &c);
    pio_sm_set_consecutive_pindirs(pio, sm, CYW_PIN_CLK, 1, true);
    gpio_set_pulls(CYW_PIN_DATA, false, true);
    gpio_set_input_hysteresis_enabled(CYW_PIN_DATA, true);
    pio_sm_exec(pio, sm, pio_encode_set(pio_pins, 1));
    pause = clock_get_hz(clk_sys) / 10000000;  // 100 ns between transfers
    return CYW_OK;
}

// gpio_set_function() and a pull-down. Each time, as pin 29 also measures the supply voltage
static inline void take_pin(uint pin) {
    hw_write_masked(&pads_bank0_hw->io[pin], PADS_BANK0_GPIO0_IE_BITS | PADS_BANK0_GPIO0_PDE_BITS,
                    PADS_BANK0_GPIO0_IE_BITS | PADS_BANK0_GPIO0_OD_BITS |
                        PADS_BANK0_GPIO0_PUE_BITS | PADS_BANK0_GPIO0_PDE_BITS);
    io_bank0_hw->io[pin].ctrl = pio_get_funcsel(pio) << IO_BANK0_GPIO0_CTRL_FUNCSEL_LSB;
#if HAS_PADS_BANK0_ISOLATION
    hw_clear_bits(&pads_bank0_hw->io[pin], PADS_BANK0_GPIO0_ISO_BITS);
#endif
}

// Sends tx words, then receives rx words. Half duplex on one data pin.
static void CYW_FAST(transfer)(const uint32_t *t, uint32_t tx, uint32_t *r, uint32_t rx) {
    if (!pio) {
        if (rx)
            memset(r, 0, rx * 4);
        return;
    }  // chip off: reads give 0
    take_pin(CYW_PIN_DATA);
    take_pin(CYW_PIN_CLK);
    gpio_put(CYW_PIN_CS, 0);
    pio_sm_set_enabled(pio, sm, false);
    pio_sm_set_wrap(pio, sm, off,
                    off + (rx ? spi_gap01_sample0_offset_end : spi_gap01_sample0_offset_lp1_end) -
                        1);
    pio_sm_clear_fifos(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_set(pio_pindirs, 1));
    pio_sm_restart(pio, sm);
    pio_sm_clkdiv_restart(pio, sm);
    pio_sm_put(pio, sm, tx * 32 - 1);
    pio_sm_exec(pio, sm, pio_encode_out(pio_x, 32));
    pio_sm_put(pio, sm, rx ? rx * 32 - 1 : 0);
    pio_sm_exec(pio, sm, pio_encode_out(pio_y, 32));
    pio_sm_exec(pio, sm, pio_encode_jmp(off));
    dma_channel_config c = dma_channel_get_default_config(ch_tx);
    channel_config_set_bswap(&c, true);
    channel_config_set_dreq(&c, pio_get_dreq(pio, sm, true));
    dma_channel_configure(ch_tx, &c, &pio->txf[sm], t, tx, true);
    if (rx) {
        c = dma_channel_get_default_config(ch_rx);
        channel_config_set_bswap(&c, true);
        channel_config_set_dreq(&c, pio_get_dreq(pio, sm, false));
        channel_config_set_write_increment(&c, true);
        channel_config_set_read_increment(&c, false);
        dma_channel_configure(ch_rx, &c, r, &pio->rxf[sm], rx, true);
    }
    pio_sm_set_enabled(pio, sm, true);
    dma_channel_wait_for_finish_blocking(ch_tx);
    if (rx)
        dma_channel_wait_for_finish_blocking(ch_rx);
    else {  // wait until the last bit is out
        uint32_t stall = 1u << (PIO_FDEBUG_TXSTALL_LSB + sm);
        pio->fdebug = stall;
        while (!(pio->fdebug & stall))
            tight_loop_contents();
        pio_sm_set_enabled(pio, sm, false);
        pio_sm_exec(pio, sm, pio_encode_set(pio_pindirs, 0));
    }
    pio_sm_exec(pio, sm, pio_encode_mov(pio_pins, pio_null));
    gpio_put(CYW_PIN_CS, 1);
    busy_wait_at_least_cycles(pause);
}

static uint32_t command(bool write, uint32_t fn, uint32_t addr, uint32_t len) {
    return (uint32_t)write << 31 | 1u << 30 | fn << 28 | (addr & 0x1ffff) << 11 | len;
}

static uint32_t CYW_FAST(reg_r)(uint32_t fn, uint32_t a, uint32_t len) {
    uint32_t h = command(false, fn, a, len), r[PAD + 1], n = fn == F1 ? PAD + 1 : 1;
    transfer(&h, 1, r, n);
    return r[n - 1];
}

static void CYW_FAST(reg_w)(uint32_t fn, uint32_t a, uint32_t v, uint32_t len) {
    uint32_t t[2] = {command(true, fn, a, len), v};
    transfer(t, 2, NULL, 0);
}

static uint32_t rev16(uint32_t v) {
    return (v >> 8 & 0x00ff00ff) | (v & 0x00ff00ff) << 8;
}  // the bus wakes up with 16-bit words

// The inside of the chip is seen through a 32 KB window.
static uint32_t CYW_FAST(at)(uint32_t a) {
    uint32_t w = a & ~0x7fffu, d = w ^ window;
    if (d & 0xff000000)
        reg_w(F1, 0x1000c, w >> 24, 1);
    if (d & 0x00ff0000)
        reg_w(F1, 0x1000b, w >> 16 & 0xff, 1);
    if (d & 0x0000ff00)
        reg_w(F1, 0x1000a, w >> 8 & 0xff, 1);
    window = w;
    return a & 0x7fff;
}

bool CYW_FAST(cyw_bus_failed)(void) {
    uint32_t f = reg_r(F0, 0x04, 1) & BUS_ERRORS;
    if (f)
        reg_w(F0, 0x04, f, 1);
    return f;
}

static bool is_up;

// After a reset the bus has 16-bit words again
bool cyw_chip_reset(void) {
    if (!is_up || reg_r(F0, 0x14, 4) == 0xFEEDBEAD)
        return false;
    uint32_t h = rev16(command(false, F0, 0x14, 4)), v;
    transfer(&h, 1, &v, 1);
    return rev16(v) == 0xFEEDBEAD;
}

void cyw_ring(void) {}

uint32_t CYW_FAST(cyw_r32)(uint32_t a) {
    return reg_r(F1, at(a) | 0x8000, 4);
}

uint16_t CYW_FAST(cyw_r16)(uint32_t a) {
    return reg_r(F1, at(a), 2);
}

void CYW_FAST(cyw_w32)(uint32_t a, uint32_t v) {
    reg_w(F1, at(a) | 0x8000, v, 4);
}

void CYW_FAST(cyw_w16)(uint32_t a, uint16_t v) {
    reg_w(F1, at(a), v, 2);
}

// Blocks of 64 bytes, the most the chip takes
void CYW_FAST(cyw_bus_read)(uint32_t a, void *to, size_t len) {
    for (uint8_t *p = to; len;) {
        uint32_t n = MIN(64 - (a & 63), len), w = (n + 3) / 4,
                 h = command(false, F1, at(a) | 0x8000, w * 4);
        transfer(&h, 1, buf, PAD + w);
        copy(p, buf + PAD, n);
        p += n;
        a += n;
        len -= n;
    }
}

void CYW_FAST(cyw_bus_write)(uint32_t a, const void *from, size_t len) {
    for (const uint8_t *p = from; len;) {
        uint32_t n = MIN(64 - (a & 63), len);
        if (n >= 4)
            n &= ~3u;
        else
            buf[1] = cyw_r32(a);  // the last 1 to 3 bytes: keep their neighbours
        uint32_t w = (n + 3) / 4;
        copy(buf + 1, p, n);
        buf[0] = command(true, F1, at(a) | 0x8000, w * 4);
        transfer(buf, 1 + w, NULL, 0);
        p += n;
        a += n;
        len -= n;
    }
}

static void core_reset(uint32_t wrap) {
    cyw_w32(wrap + AI_RESETCTRL, 1);
    sleep_us(10);
}

static void core_start(uint32_t wrap) {
    cyw_w32(wrap + AI_IOCTRL, 3);
    cyw_w32(wrap + AI_RESETCTRL, 0);
    sleep_us(10);
    cyw_w32(wrap + AI_IOCTRL, 1);
}

void cyw_down(void) {
    bus_free();
    gpio_init(CYW_PIN_ON);  // leaves the output low
    gpio_set_dir(CYW_PIN_ON, true);
    cyw_bt_owner = CYW_BT_FREE;
    cyw_running[0] = cyw_running[1] = NULL;
    is_up = false;
}

static int bring_up(void) {
    cyw_down();
    uint32_t div = 960 / clock_mhz;
    gpio_init(CYW_PIN_DATA);
    gpio_set_dir(CYW_PIN_DATA, true);
    gpio_put(CYW_PIN_DATA, 0);
    gpio_init(CYW_PIN_CS);
    gpio_put(CYW_PIN_CS, 1);
    gpio_set_dir(CYW_PIN_CS, true);
    sleep_ms(20);
    gpio_put(CYW_PIN_ON, 1);
    sleep_ms(CYW_POWER_MS);
    gpio_set_dir(CYW_PIN_DATA, false);
    if (bus_claim())
        return CYW_E_PIO;
    int i;
    uint32_t h = rev16(command(false, F0, 0x14, 4)), v = 0;
    for (i = 0; i < 100; i++) {
        transfer(&h, 1, &v, 1);
        if (rev16(v) == 0xFEEDBEAD)
            break;
        sleep_ms(1);
    }
    if (i == 100)
        return CYW_E_NO_CHIP;
    uint32_t t[2] = {rev16(command(true, F0, 0, 4)),
                     rev16(0x000204B3)};  // 32-bit words, big endian, high speed, response delay 4
    transfer(t, 2, NULL, 0);
    if (reg_r(F0, 0x14, 4) != 0xFEEDBEAD)
        return CYW_E_NO_CHIP;
    reg_w(F0, 0x1d, PAD * 4, 1);  // padding of F1 reads
    cyw_bus_error();              // forget old ones
    reg_w(F1, 0x1000a, 0, 1);
    reg_w(F1, 0x1000b, 0, 1);
    reg_w(F1, 0x1000c, 0x18, 1);
    window = 0x18000000;
    reg_w(F1, 0x1000e, 0x08, 1);  // slow clock
    for (i = 0; i < 20 && !(reg_r(F1, 0x1000e, 1) & 0x40); i++)
        sleep_ms(1);
    if (i == 20)
        return CYW_E_CLOCK;
    reg_w(F1, 0x1000e, 0, 1);
    chip_id = cyw_r32(CC_CHIP_ID);
    if ((chip_id & 0xffff) != 43439)
        return CYW_E_OTHER_CHIP;
    core_reset(CM3_WRAP);
    core_reset(SOCSRAM_WRAP);
    core_start(SOCSRAM_WRAP);
    cyw_w32(SOCSRAM_BANK_INDEX, 3);
    cyw_w32(SOCSRAM_BANK_PDA, 0);      // power for the last bank of RAM
    cyw_w32(PMU_MAX_RES, 0x7fffffff);  // the PLL, the fast clock and the PHY clock may run
    if (div != 10) {
        cyw_w32(PMU_PLL_ADDR, 4);
        // the CPU, and the buses with the MAC; the others belong to the radio
        cyw_w32(PMU_PLL_DATA, (cyw_r32(PMU_PLL_DATA) & 0xffff0000) | div << 8 | div);
        cyw_w32(PMU_CONTROL, cyw_r32(PMU_CONTROL) | 1 << 10);
    }
    reg_w(F1, 0x1000e, 0x10, 1);  // fast clock
    for (i = 0; i < 100 && !(reg_r(F1, 0x1000e, 1) & 0x80); i++)
        sleep_ms(1);
    if (i == 100)
        return CYW_E_CLOCK;
    return cyw_bus_error();
}

int cyw_up(void) {
    int e = bring_up();
    if (e)
        cyw_down();
    is_up = !e;
    return e;
}

int cyw_wifi_set_mhz(uint32_t mhz) {
    if (mhz < 60 || mhz > 192)
        return CYW_E_BAD_MHZ;
    uint32_t was = clock_mhz;
    clock_mhz = 960 / (960 / mhz);
    return is_up && clock_mhz != was ? cyw_up() : CYW_OK;
}

static void pin_connect(uint32_t pin) {  // to the GPIO registers; after a reset it is not
    cyw_w32(CC_PIN_GROUP, 0);
    cyw_w32(CC_PIN_FUNCTION, (cyw_r32(CC_PIN_FUNCTION) & ~(0xfu << 4 * pin)) | 1u << 4 * pin);
}

void cyw_pin_out(uint32_t pin, bool high) {
    pin_connect(pin);
    cyw_w32(CC_GPIO_CONTROL, cyw_r32(CC_GPIO_CONTROL) & ~(1u << pin));  // the pin belongs to us
    cyw_w32(CC_GPIO_OUT, (cyw_r32(CC_GPIO_OUT) & ~(1u << pin)) | (uint32_t)high << pin);
    cyw_w32(CC_GPIO_OE, cyw_r32(CC_GPIO_OE) | 1u << pin);
}

bool cyw_pin_in(uint32_t pin) {
    pin_connect(pin);
    return cyw_r32(CC_GPIO_IN) >> pin & 1;
}

uint32_t cyw_chip_id(void) {
    return chip_id;
}

void cyw_halt(void) {
    cyw_w32(PMU_WATCHDOG, 0);  // else it would end the next program
    core_reset(CM3_WRAP);
    cyw_stopped[CYW_WIFI_CPU] = true;
}

int cyw_stop(const cyw_program_t *p) {
    if (cyw_running[p->bt] != p)
        return CYW_OK;
    if (p->bt)
        return CYW_E_BT_BUSY;
    cyw_halt();
    return CYW_OK;
}

static int wifi_start(const cyw_program_t *p) {
    cyw_box_init(CYW_WIFI_CPU, clock_mhz, p);
    core_start(CM3_WRAP);
    return cyw_wait_state(CYW_WIFI_CPU, CYW_ALIVE);
}

static int start(const cyw_program_t *p) {
    if (p->wifi)
        return CYW_E_MODE;
    int e = is_up && !cyw_chip_reset() ? CYW_OK : cyw_up();
    if (e)
        return e;
    if (p->bt)
        return cyw_bt_run(p);
    if (p->len > CYW_RAM_TOP)
        return CYW_E_TOO_BIG;
    cyw_halt();
    cyw_write(0, p->image, p->len);
    return wifi_start(p);
}

int cyw_run(const cyw_program_t *p) {
    return cyw_bus_result(start(p));
}

static uint32_t image_timeout = 1000;
const cyw_program_t cyw_image = {.name = "chip", .timeout_ms = &image_timeout};

int cyw_go(void) {
    return cyw_bus_result(wifi_start(&cyw_image));
}
