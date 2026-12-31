// SPDX-License-Identifier: MIT
// Programs next to the Wi-Fi firmware. The way into the chip is the bus of cyw43-driver, under the lock of
// pico_cyw43_arch; the loader in the firmware (chip/loader.c) gets memory for the program and calls it.
#include <string.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "cyw43_internal.h"
#include "cyw43_spi.h"
#include "cyw/host.h"
#include "cyw/regs.h"
#include "../chip/firmware.h"
#include "private.h"

enum { ALIGN = 256 };  // the stack begins at such an address
enum { KEEP_FREE = 56 * 1024 };  // for the firmware; it was tested with 59 KB left
enum { CHIPCOMMON = 0x18000000, LONG_ACCESS = 0x8000 };

static uint32_t block, call_seq;
static bool running;
static bool too_early;  // an access before the driver has switched the chip on; it would never end
static uint32_t buf[16];

enum { BUS_ERRORS = 0x81 };  // data not ready, write too fast

static cyw43_int_t *driver(void) {
    return (cyw43_int_t *)&cyw43_state.cyw43_ll;
}

static uint32_t at(uint32_t a) {
    cyw43_int_t *d = driver();
    uint32_t w = a & ~0x7fffu, change = w ^ d->cur_backplane_window;
    if (change & 0xff000000)
        cyw43_write_reg_u8(d, BACKPLANE_FUNCTION, 0x1000c, w >> 24);
    if (change & 0x00ff0000)
        cyw43_write_reg_u8(d, BACKPLANE_FUNCTION, 0x1000b, w >> 16 & 0xff);
    if (change & 0x0000ff00)
        cyw43_write_reg_u8(d, BACKPLANE_FUNCTION, 0x1000a, w >> 8 & 0xff);
    d->cur_backplane_window = w;
    return a & 0x7fff;
}

static bool bus_errors(void) {
    uint32_t f = cyw43_read_reg_u16(driver(), BUS_FUNCTION, SPI_INTERRUPT_REGISTER) & BUS_ERRORS;
    if (f)
        cyw43_write_reg_u16(driver(), BUS_FUNCTION, SPI_INTERRUPT_REGISTER, f);
    return f;
}

// cyw43_arch_init() alone is not enough, the chip comes on with the station or access point mode
static bool chip_on(void) {
    return cyw43_state.initted && cyw43_poll;
}

static bool begin(void) {
    if (!chip_on()) {
        too_early = true;
        return false;
    }
    cyw43_thread_enter();
    cyw43_ll_bus_sleep(&cyw43_state.cyw43_ll, false);  // the driver lets the bus sleep when it has nothing to do
    return true;
}

static void end(void) {
    at(CHIPCOMMON);
    cyw43_thread_exit();
}

// A late packet of the driver sets the flag as well. Only a blocked bus sets it again.
bool cyw_bus_failed(void) {
    bool early = too_early;
    too_early = false;
    if (early || !chip_on() || !begin())
        return early;
    bool f = bus_errors();
    if (f) {
        cyw43_read_reg_u32(driver(), BACKPLANE_FUNCTION, at(CHIPCOMMON) | LONG_ACCESS);
        f = bus_errors();
    }
    end();
    return f;
}

bool cyw_chip_reset(void) {
    return false;  // the driver notices it
}

uint32_t cyw_r32(uint32_t a) {
    if (!begin())
        return 0;
    uint32_t v = cyw43_read_reg_u32(driver(), BACKPLANE_FUNCTION, at(a) | LONG_ACCESS);
    end();
    return v;
}

uint16_t cyw_r16(uint32_t a) {
    if (!begin())
        return 0;
    uint16_t v = cyw43_read_reg_u16(driver(), BACKPLANE_FUNCTION, at(a));
    end();
    return v;
}

void cyw_w32(uint32_t a, uint32_t v) {
    if (!begin())
        return;
    cyw43_write_reg_u32(driver(), BACKPLANE_FUNCTION, at(a) | LONG_ACCESS, v);
    end();
}

void cyw_w16(uint32_t a, uint16_t v) {
    if (!begin())
        return;
    cyw43_write_reg_u16(driver(), BACKPLANE_FUNCTION, at(a), v);
    end();
}

// Blocks of 64 bytes, the most the chip takes; Wi-Fi gets a chance after every 16 of them
void cyw_bus_read(uint32_t a, void *to, size_t len) {
    uint8_t *p = to;
    if (!chip_on())
        memset(to, 0, len);
    while (len) {
        if (!begin())
            return;
        for (int i = 0; i < 16 && len; i++) {
            uint32_t n = MIN(64 - (a & 63), len);
            cyw43_read_bytes(driver(), BACKPLANE_FUNCTION, at(a) | LONG_ACCESS, (n + 3) & ~3u,
                             (uint8_t *)buf);
            memcpy(p, buf, n);
            p += n;
            a += n;
            len -= n;
        }
        end();
    }
}

void cyw_bus_read_start(uint32_t a, void *to, size_t len) {
    cyw_bus_read(a, to, len);
}

bool cyw_bus_busy(void) {
    return false;
}

void cyw_bus_write(uint32_t a, const void *from, size_t len) {
    const uint8_t *p = from;
    while (len) {
        if (!begin())
            return;
        for (int i = 0; i < 16 && len; i++) {
            uint32_t n = MIN(64 - (a & 63), len);
            if (n >= 4)
                n &= ~3u;
            else  // the last 1 to 3 bytes: keep their neighbours
                buf[0] = cyw43_read_reg_u32(driver(), BACKPLANE_FUNCTION, at(a) | LONG_ACCESS);
            memcpy(buf, p, n);
            cyw43_write_bytes(driver(), BACKPLANE_FUNCTION, at(a) | LONG_ACCESS, (n + 3) & ~3u,
                              (const uint8_t *)buf);
            p += n;
            a += n;
            len -= n;
        }
        end();
    }
}

#define MAIL(f) (FW_MAILBOX + offsetof(fw_mailbox_t, f))

void cyw_ring(void) {
    cyw_w32(SDIO_MAILBOX, SDIO_MAILBOX_INT_ACK_M);
}

static void ask(uint32_t what, uint32_t arg) {
    uint32_t t[2] = {what, arg};
    cyw_write(MAIL(what), t, sizeof t);
    cyw_w32(MAIL(seq), ++call_seq);
    cyw_ring();
}

static bool answer(uint32_t *result, uint32_t ms) {
    absolute_time_t late = make_timeout_time_ms(ms);
    while (cyw_r32(MAIL(done)) != call_seq)
        if (time_reached(late))
            return false;
    if (result)
        *result = cyw_r32(MAIL(result));
    return true;
}

static int get_memory(uint32_t *to, uint32_t bytes) {
    *to = 0;
    ask(FW_MALLOC, bytes);
    if (!answer(to, 1000))
        return CYW_E_TIMEOUT;
    return *to ? CYW_OK : CYW_E_TOO_BIG;
}

static void give_back(uint32_t a) {
    if (!a)
        return;
    ask(FW_FREE, a);
    answer(NULL, 1000);
}

// The largest free block; also adds up all of them
static uint32_t largest(uint32_t *start, uint32_t *all) {
    uint32_t best = 0, sum = 0, a = cyw_r32(FW_FREE_LIST);
    for (int i = 0; a && a < CYW_RAM_BYTES && i < 100; i++) {
        uint32_t b[2];
        cyw_read(a, b, 8);
        sum += b[0];
        if (b[0] > best) {
            best = b[0];
            *start = a;
        }
        a = b[1];
    }
    *all = sum;
    return best;
}

static int place(const cyw_program_t *p) {
    uint32_t start, all, bytes = p->total + ALIGN;
    if (largest(&start, &all) < bytes || all < bytes + KEEP_FREE)
        return CYW_E_TOO_BIG;
    int e = get_memory(&block, bytes);
    cyw_wifi_base = (block + ALIGN - 1) & ~(ALIGN - 1);
    return e;
}

static bool load(const cyw_program_t *p) {
    const uint32_t *image = p->image;
    uint32_t part[64], next = 0;
    for (uint32_t i = 0; i < p->len / 4; i += 64) {
        uint32_t n = MIN(64, p->len / 4 - i);
        if (!p->read)
            memcpy(part, image + i, n * 4);
        else if (!p->read(part, n * 4))
            return false;
        for (; next < p->move_count && p->moved[next] < i + n; next++)
            part[p->moved[next] - i] += cyw_wifi_base;
        cyw_write(cyw_wifi_base + i * 4, part, n * 4);
    }
    return true;
}

uint32_t cyw_wifi_free(void) {
    uint32_t start, all;
    if (!chip_on())
        return 0;
    largest(&start, &all);
    return all;
}

static int stop(void) {
    if (running) {
        cyw_w32(cyw_box_at[CYW_WIFI_CPU] + offsetof(cyw_box_t, state), 0);
        cyw_ring();
        if (!answer(NULL, 1000))
            return CYW_E_TIMEOUT;  // it hangs, so its memory stays in use
        running = false;
    }
    give_back(block);
    block = cyw_wifi_base = 0;
    cyw_running[CYW_WIFI_CPU] = NULL;
    return CYW_OK;
}

int cyw_stop(const cyw_program_t *p) {
    return cyw_running[CYW_WIFI_CPU] == p ? stop() : CYW_OK;
}

static int start(const cyw_program_t *p) {
    if (!p->wifi)
        return CYW_E_MODE;
    if (!chip_on() || cyw_r32(MAIL(magic)) != FW_LOADER_ON)
        return CYW_E_NO_WIFI;
    uint32_t seq = cyw_r32(MAIL(seq));
    if (seq != call_seq || !seq) {  // the firmware was started anew
        call_seq = seq;
        running = false;
        block = cyw_wifi_base = 0;
        cyw_bus_error();  // forget old ones
    }
    int e = stop();
    e = e ? e : place(p);
    if (e)
        return e;
    if (!load(p)) {
        stop();
        return CYW_E_NO_START;
    }
    cyw_box_at[CYW_WIFI_CPU] = cyw_wifi_base + p->box;
    cyw_log_at[CYW_WIFI_CPU] = cyw_wifi_base + p->log;
    cyw_box_init(CYW_WIFI_CPU, FW_MHZ, p);
    ask(FW_CALL, cyw_wifi_base);  // cyw_start() is the first function
    running = true;
    return cyw_wait_state(CYW_WIFI_CPU, CYW_ALIVE);
}

int cyw_run(const cyw_program_t *p) {
    return cyw_bus_result(start(p));
}
