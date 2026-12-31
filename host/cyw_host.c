// SPDX-License-Identifier: MIT AND BSD-3-Clause
// gSPI bus and chip start without the Wi-Fi driver. The bus is described in the CYW43439 datasheet
// (gSPI). The PIO program cyw_gspi.pio runs whole transactions by itself; two DMA channels feed it
// and store what it reads. The setup of the pins follows cyw43_bus_pio_spi.c of pico-sdk
// (BSD-3-Clause, Raspberry Pi).
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "cyw_gspi.pio.h"
#include "cyw/host.h"
#include "cyw/regs.h"
#include "private.h"

#ifndef CYW_PIN_ON
#define CYW_PIN_ON   23
#define CYW_PIN_DATA 24
#define CYW_PIN_CS   25  // the pin after CYW_PIN_DATA
#define CYW_PIN_CLK  29
#endif
#ifndef CYW_POWER_MS
#define CYW_POWER_MS 50  // from power to the first bus access; the chip answers after about 20
#endif
#ifndef CYW_BUS_HZ
// The bus clock is the system clock / 2, 3, 4 ...: the fastest up to this
#define CYW_BUS_HZ 50000000
#endif
#ifndef CYW_BUS_PAD
// Bytes before the data of an F1 read, time for the chip to fetch it. RAM needs less than 0.8 us,
// the Bluetooth radio needs a longer delay (see at())
#define CYW_BUS_PAD 16
#endif

enum { F0, F1 };  // bus functions: the bus itself, the inside of the chip

enum { BUS_ERRORS = 0x99 };  // data not ready, command, data, write too fast; writing 1 clears them

enum { JOBS = 102 };
// Three words per read, including a partial first block. Each of up to two window changes
// can write the response delay and three address bytes.
_Static_assert(JOBS >= 3 * ((CYW_BUS_RUN + 63) / 64 + 1) + 2 * 12, "job buffer too small");

static PIO pio;
static uint sm, off;
static int ch_tx = -1, ch_rx = -1;
static uint32_t window, f1_pad, clock_mhz = 96, chip_id;
static uint32_t job[JOBS], jobs;  // transactions for the PIO program, see cyw_gspi.pio
static uint32_t buf[16];

static void bus_free(void) {
    if (!pio)
        return;
    gpio_set_function(CYW_PIN_CS, GPIO_FUNC_SIO);  // high since bring_up()
    pio_sm_set_enabled(pio, sm, false);
    pio_remove_program_and_unclaim_sm(&cyw_gspi_program, pio, sm, off);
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
    jobs = 0;
}

static int bus_claim(void) {
    // A bit takes `bit` cycles of the system clock. If that is an odd number, the longer half is
    // the one before the edge that takes the data: low when sending, high when receiving
    uint32_t hz = clock_get_hz(clk_sys), bit = MAX((hz + CYW_BUS_HZ - 1) / CYW_BUS_HZ, 2u),
             more = ((bit + 1) / 2 - 1) << 8, less = (bit / 2 - 1) << 8,
             gap = MIN(MAX(hz / 10000000, 3u), 18u) - 3;  // CS stays high for 100 ns
    uint16_t code[count_of(cyw_gspi_program_instructions)];
    pio_program_t program = cyw_gspi_program;
    memcpy(code, cyw_gspi_program_instructions, sizeof code);
    code[cyw_gspi_offset_put] |= more;
    code[cyw_gspi_offset_put + 1] |= less;
    code[cyw_gspi_offset_pad] |= more;
    code[cyw_gspi_offset_pad_low] |= less;
    code[cyw_gspi_offset_get] |= less;
    code[cyw_gspi_offset_get + 1] |= more;
    code[cyw_gspi_offset_idle] |= gap << 8;
    program.instructions = code;
    if (!pio_claim_free_sm_and_add_program_for_gpio_range(&program, &pio, &sm, &off, CYW_PIN_DATA,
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
    pio_sm_config c = cyw_gspi_program_get_default_config(off);
    sm_config_set_out_pins(&c, CYW_PIN_DATA, 1);
    sm_config_set_in_pins(&c, CYW_PIN_DATA);
    sm_config_set_set_pins(&c, CYW_PIN_DATA, 2);
    sm_config_set_sideset_pins(&c, CYW_PIN_CLK);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_out_shift(&c, false, true, 32);
    gpio_set_drive_strength(CYW_PIN_CLK, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_slew_rate(CYW_PIN_CLK, GPIO_SLEW_RATE_FAST);
    pio_set_input_sync_bypass_with_mask64(pio, 1ull << CYW_PIN_DATA, 1ull << CYW_PIN_DATA);
    gpio_set_pulls(CYW_PIN_DATA, false, true);
    gpio_set_input_hysteresis_enabled(CYW_PIN_DATA, true);
    pio_sm_init(pio, sm, off + cyw_gspi_offset_idle, &c);
    uint64_t pins = 1ull << CYW_PIN_DATA | 1ull << CYW_PIN_CS | 1ull << CYW_PIN_CLK;
    pio_sm_set_pins_with_mask64(pio, sm, 1ull << CYW_PIN_CS, pins);
    pio_sm_set_pindirs_with_mask64(pio, sm, 1ull << CYW_PIN_CS | 1ull << CYW_PIN_CLK, pins);
    gpio_set_function(CYW_PIN_CS, pio_get_funcsel(pio));

    // The channels keep their setting; a transfer only gets its address and length
    dma_channel_config d = dma_channel_get_default_config(ch_tx);
    channel_config_set_bswap(&d, true);
    channel_config_set_dreq(&d, pio_get_dreq(pio, sm, true));
    dma_channel_configure(ch_tx, &d, &pio->txf[sm], NULL, 0, false);
    d = dma_channel_get_default_config(ch_rx);
    channel_config_set_bswap(&d, true);
    channel_config_set_dreq(&d, pio_get_dreq(pio, sm, false));
    channel_config_set_write_increment(&d, true);
    channel_config_set_read_increment(&d, false);
    dma_channel_configure(ch_rx, &d, NULL, &pio->rxf[sm], 0, false);
    pio_sm_set_enabled(pio, sm, true);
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

// ---- Transactions -------------------------------------------------------------------------------
// add_read() and add_write() collect them in job[], go() starts them and returns at once. The next
// add waits until they are over, so does bus_wait().

bool cyw_bus_busy(void) {
    return pio && (dma_channel_is_busy(ch_tx) || dma_channel_is_busy(ch_rx));
}

static __noinline void bus_wait(void) {
    if (!pio)
        return;
    while (cyw_bus_busy())
        tight_loop_contents();
    uint32_t stall = 1u << (PIO_FDEBUG_TXSTALL_LSB + sm);  // the program waits for more: CS is high
    pio->fdebug = stall;
    while (!(pio->fdebug & stall))
        tight_loop_contents();
}

static __noinline uint32_t *add(uint32_t words) {
    if (!jobs)
        bus_wait();
    jobs += words;
    return job + jobs - words;
}

// The DMA turns the bytes of each word around, as the chip wants its commands and data
static void add_read(uint32_t command, uint32_t words, uint32_t pad_bytes) {
    uint32_t *j = add(3);
    j[0] = __builtin_bswap32(31u << 16 | words * 32);
    j[1] = command;
    j[2] = __builtin_bswap32(pad_bytes * 8);
}

static uint32_t *add_write(uint32_t command, uint32_t words) {  // returns the place for the data
    uint32_t *j = add(2 + words);
    j[0] = __builtin_bswap32(((1 + words) * 32 - 1) << 16);
    j[1] = command;
    return j + 2;
}

static __noinline void go(uint32_t *to, uint32_t words) {
    uint32_t n = jobs;
    jobs = 0;
    if (!pio) {  // chip off: reads give 0
        if (words)
            memset(to, 0, words * 4);
        return;
    }
    take_pin(CYW_PIN_DATA);
    take_pin(CYW_PIN_CLK);
    if (words)
        dma_channel_transfer_to_buffer_now(ch_rx, to, words);
    dma_channel_transfer_from_buffer_now(ch_tx, job, n);
}

static uint32_t command(bool write, uint32_t fn, uint32_t addr, uint32_t len) {
    return (uint32_t)write << 31 | 1u << 30 | fn << 28 | (addr & 0x1ffff) << 11 | len;
}

static uint32_t get(uint32_t command, uint32_t pad_bytes) {
    uint32_t v;
    add_read(command, 1, pad_bytes);
    go(&v, 1);
    bus_wait();
    return v;
}

static void put(uint32_t command, uint32_t v) {
    *add_write(command, 1) = v;
    go(NULL, 0);
    bus_wait();
}

static uint32_t reg_r(uint32_t fn, uint32_t a, uint32_t len) {
    return get(command(false, fn, a, len), fn == F1 ? f1_pad : 0);
}

static void reg_w(uint32_t fn, uint32_t a, uint32_t v, uint32_t len) {
    put(command(true, fn, a, len), v);
}

static uint32_t rev16(uint32_t v) {
    return (v >> 8 & 0x00ff00ff) | (v & 0x00ff00ff) << 8;
}  // the bus wakes up with 16-bit words

// The inside of the chip is seen through a 32 KB window. Adds the transactions that move it
static uint32_t at(uint32_t a) {
    uint32_t w = a & ~0x7fffu, d = w ^ window;
    if (d & 0xff000000) {
        // F1 has one response delay. Change it with the window, in the same DMA job.
        // On Pico 2 W at 50 MHz, 16 bytes were too short for BT_LE_HEARD, 32 worked.
        uint32_t pad = (w >> 24) == (CYW_BT_WINDOW >> 24) ? MAX(32, CYW_BUS_PAD) : CYW_BUS_PAD;
        if (pad != f1_pad) {
            *add_write(command(true, F0, 0x1d, 1), 1) = pad;
            f1_pad = pad;
        }
        *add_write(command(true, F1, 0x1000c, 1), 1) = w >> 24;
    }
    if (d & 0x00ff0000)
        *add_write(command(true, F1, 0x1000b, 1), 1) = w >> 16 & 0xff;
    if (d & 0x0000ff00)
        *add_write(command(true, F1, 0x1000a, 1), 1) = w >> 8 & 0xff;
    window = w;
    return a & 0x7fff;
}

bool cyw_bus_failed(void) {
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
    return rev16(get(rev16(command(false, F0, 0x14, 4)), 0)) == 0xFEEDBEAD;
}

void cyw_ring(void) {}

uint32_t cyw_r32(uint32_t a) {
    return reg_r(F1, at(a) | 0x8000, 4);
}

uint16_t cyw_r16(uint32_t a) {
    return reg_r(F1, at(a), 2);
}

void cyw_w32(uint32_t a, uint32_t v) {
    reg_w(F1, at(a) | 0x8000, v, 4);
}

void cyw_w16(uint32_t a, uint16_t v) {
    reg_w(F1, at(a), v, 2);
}

// The chip takes 64 bytes in a transaction, up to an address that is a multiple of 64. Starts as
// many transactions as it takes and returns; the data goes straight to `to`
static void read_start(uint32_t a, uint32_t *to, uint32_t words) {
    for (uint32_t left = words, n; left; left -= n, a += n * 4) {
        n = MIN(16 - (a >> 2 & 15), left);
        uint32_t addr = at(a) | 0x8000;  // at() sets f1_pad before we use it
        add_read(command(false, F1, addr, n * 4), n, f1_pad);
    }
    go(to, words);
}

void cyw_bus_read_start(uint32_t a, void *to, size_t len) {
    read_start(a, to, len / 4);
}

void cyw_bus_read(uint32_t a, void *to, size_t len) {
    for (uint8_t *p = to; len;) {
        uint32_t n;
        if (len >= 4 && !((uintptr_t)p & 3)) {
            n = MIN(len & ~3u, CYW_BUS_RUN);
            read_start(a, (uint32_t *)p, n / 4);
        } else {  // the DMA stores whole words at whole addresses
            n = MIN(len, sizeof buf);
            read_start(a, buf, (n + 3) / 4);
            bus_wait();
            memcpy(p, buf, n);
        }
        p += n;
        a += n;
        len -= n;
    }
    bus_wait();
}

void cyw_bus_write(uint32_t a, const void *from, size_t len) {
    for (const uint8_t *p = from; len;) {
        uint32_t n = MIN(64 - (a & 63), len), last = 0;
        if (n >= 4)
            n &= ~3u;
        else
            last = cyw_r32(a);  // the last 1 to 3 bytes: keep their neighbours
        uint32_t w = (n + 3) / 4, *data = add_write(command(true, F1, at(a) | 0x8000, w * 4), w);
        data[0] = last;
        memcpy(data, p, n);
        go(NULL, 0);
        p += n;
        a += n;
        len -= n;
    }
    bus_wait();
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
    cyw_cancel_pop();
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
    for (i = 0; i < 100; i++) {
        if (rev16(get(rev16(command(false, F0, 0x14, 4)), 0)) == 0xFEEDBEAD)
            break;
        sleep_ms(1);
    }
    if (i == 100)
        return CYW_E_NO_CHIP;
    // 32-bit words, big endian, high speed, response delay 4
    put(rev16(command(true, F0, 0, 4)), rev16(0x000204B3));
    if (reg_r(F0, 0x14, 4) != 0xFEEDBEAD)
        return CYW_E_NO_CHIP;
    f1_pad = CYW_BUS_PAD;
    reg_w(F0, 0x1d, f1_pad, 1);  // padding of F1 reads
    cyw_bus_error();                  // forget old ones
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
    cyw_cancel_pop();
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
