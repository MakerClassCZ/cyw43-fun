// SPDX-License-Identifier: MIT
// Talking to a running program, the same for cyw_host and cyw_wifi.
#include <string.h>
#include "pico/stdlib.h"
#include "cyw/program.h"
#include "cyw/regs.h"
#include "private.h"

uint8_t cyw_bt_owner;
const cyw_program_t *cyw_running[2];
bool cyw_stopped[2];
uint32_t cyw_wifi_base;
uint32_t cyw_box_at[2] = {CYW_BOX_ADDR, CYW_BT_BOX_ADDR};
#define BOX(cpu, f) (cyw_box_at[cpu] + offsetof(cyw_box_t, f))

static struct {
    uint32_t seq;
    bool busy;         // a call was sent and nobody saw its end yet
    bool waits;        // its result was not collected yet
    uint32_t command;  // which one
} calls[2];

static struct {
    const cyw_program_t *p;
    uint32_t at, slots, out, n;
} pop;  // the items that cyw_pop_start() reads

static bool loaded(const cyw_program_t *p) {
    return cyw_running[p->bt] == p;
}

static bool runs(const cyw_program_t *p) {
    return loaded(p) && !cyw_stopped[p->bt];
}

void cyw_box_init(int cpu, uint32_t mhz, const cyw_program_t *p) {
    cyw_box_t b = {.mhz = mhz};
    cyw_write(cyw_box_at[cpu], &b, sizeof b);
    memset(&calls[cpu], 0, sizeof calls[cpu]);
    cyw_log_reset(cpu);
    cyw_running[cpu] = p;
    cyw_stopped[cpu] = false;
}

int cyw_wait_state(int cpu, uint32_t want) {
    for (int i = 0; i < 5000; i++) {
        uint32_t s = cyw_r32(BOX(cpu, state));
        if (s == want)
            return CYW_OK;
        if (s == CYW_FAULT)
            return CYW_E_FAULT;
        sleep_us(100);
    }
    return CYW_E_NO_START;
}

// ---- Failed accesses ----------------------------------------------------------------------------
// The chip keeps a flag when an access fails. A library function looks at it once, when it ends,
// and returns CYW_E_BUS itself. That clears the flag, so `untold` keeps the failure for
// cyw_bus_error(): the caller's own cyw_r32() or cyw_read() before it may have been the one.

static bool untold;

int cyw_bus_result(int e) {
    if (!cyw_bus_failed() && !(e && cyw_chip_reset()))
        return e;
    untold = true;
    return cyw_chip_reset() ? CYW_E_RESET : CYW_E_BUS;
}

int cyw_bus_error(void) {
    int e = cyw_bus_result(untold ? CYW_E_BUS : CYW_OK);
    untold = false;
    return e;
}

// ---- Memory -------------------------------------------------------------------------------------

void cyw_read(uint32_t a, void *to, size_t len) {
    uint32_t skip = a & 3;
    if (skip && len) {
        uint32_t w = cyw_r32(a - skip), n = MIN(4 - skip, len);
        memcpy(to, (uint8_t *)&w + skip, n);
        a += n;
        to = (uint8_t *)to + n;
        len -= n;
    }
    cyw_bus_read(a, to, len);
}

void cyw_write(uint32_t a, const void *from, size_t len) {
    uint32_t skip = a & 3;
    if (skip && len) {
        uint32_t w = cyw_r32(a - skip), n = MIN(4 - skip, len);
        memcpy((uint8_t *)&w + skip, from, n);
        cyw_w32(a - skip, w);
        a += n;
        from = (const uint8_t *)from + n;
        len -= n;
    }
    cyw_bus_write(a, from, len);
}

uint32_t cyw_address(const cyw_program_t *p, uint32_t at) {
    return p->wifi ? cyw_wifi_base + at : at;
}

void cyw_put(const cyw_program_t *p, uint32_t at, const void *from, size_t bytes) {
    cyw_write(cyw_address(p, at), from, bytes);
}

void cyw_get(const cyw_program_t *p, uint32_t at, void *to, size_t bytes) {
    cyw_read(cyw_address(p, at), to, bytes);
}

static int check_items(const cyw_program_t *p, uint32_t length, uint32_t first, uint32_t count) {
    if (!loaded(p))
        return CYW_E_NOT_RUNNING;
    return first > length || count > length - first ? CYW_E_RANGE : CYW_OK;
}

int cyw_get_items(const cyw_program_t *p, uint32_t at, uint32_t size, uint32_t length, uint32_t first,
                  uint32_t count, void *to) {
    int e = check_items(p, length, first, count);
    if (e)
        return e;
    cyw_get(p, at + first * size, to, count * size);
    return cyw_bus_result(CYW_OK);
}

int cyw_put_items(const cyw_program_t *p, uint32_t at, uint32_t size, uint32_t length, uint32_t first,
                  uint32_t count, const void *from) {
    int e = check_items(p, length, first, count);
    if (e)
        return e;
    cyw_put(p, at + first * size, from, count * size);
    return cyw_bus_result(CYW_OK);
}

// ---- Queues -------------------------------------------------------------------------------------
// A queue is cyw_queue_t: in, out, lost, unused, then the items. The chip moves `in`, we move `out`.

// How many items wait, `most` at most. *out: the oldest; *first: how many up to the end of the array
static int waiting(const cyw_program_t *p, uint32_t at, uint32_t slots, uint32_t most, uint32_t *out,
                   uint32_t *first) {
    uint32_t q[2], n = 0;
    if (!loaded(p))
        return CYW_E_NOT_RUNNING;
    cyw_get(p, at, q, sizeof q);
    uint32_t in = q[0];
    *out = q[1];
    if (in < slots && *out < slots)
        n = MIN(in < *out ? in + slots - *out : in - *out, most);
    *first = MIN(n, slots - *out);
    return n ? (int)n : cyw_bus_result(CYW_OK);  // else the check comes after the items
}

static int taken(const cyw_program_t *p, uint32_t at, uint32_t slots, uint32_t out, uint32_t n) {
    int e = cyw_bus_result(CYW_OK);
    if (e)
        return e;  // the items stay in the queue
    out = out + n < slots ? out + n : out + n - slots;
    cyw_put(p, at + 4, &out, 4);
    e = cyw_bus_result(CYW_OK);
    return e ? e : (int)n;
}

int cyw_pop_items(const cyw_program_t *p, uint32_t at, uint32_t size, uint32_t length, void *to,
                  uint32_t most) {
    uint32_t out, first, slots = length + 1, items = at + 16;
    if (pop.n)
        return CYW_E_BUSY;
    int n = waiting(p, at, slots, most, &out, &first);
    if (n <= 0)
        return n;
    cyw_get(p, items + out * size, to, first * size);
    cyw_get(p, items, (uint8_t *)to + first * size, (n - first) * size);
    return taken(p, at, slots, out, n);
}

// Up to the end of the array and CYW_BUS_RUN bytes; what follows comes with the next call
int cyw_pop_start(const cyw_program_t *p, uint32_t at, uint32_t size, uint32_t length, void *to,
                  uint32_t most) {
    uint32_t out, n, slots = length + 1, a = at + 16;
    if (pop.n)
        return CYW_E_BUSY;
    int e = waiting(p, at, slots, most, &out, &n);
    if (e <= 0)
        return e;
    a += out * size;
    if (!(size & 3) && !((uintptr_t)to & 3) && size <= CYW_BUS_RUN) {
        n = MIN(n, CYW_BUS_RUN / size);
        cyw_bus_read_start(cyw_address(p, a), to, n * size);
    } else
        cyw_get(p, a, to, n * size);
    pop.p = p, pop.at = at, pop.slots = slots, pop.out = out, pop.n = n;
    return n;
}

void cyw_cancel_pop(void) {
    pop.n = 0;
}

bool cyw_pop_ready(void) {
    return !cyw_bus_busy();
}

int cyw_pop_finish(void) {
    uint32_t n = pop.n;
    pop.n = 0;
    return n ? taken(pop.p, pop.at, pop.slots, pop.out, n) : 0;  // waits for the read
}

// ---- Calls --------------------------------------------------------------------------------------

static bool done(int cpu) {
    if (calls[cpu].busy && cyw_r32(BOX(cpu, done)) == calls[cpu].seq)
        calls[cpu].busy = false;
    return !calls[cpu].busy;
}

int cyw_may_call(const cyw_program_t *p) {
    int cpu = p->bt;
    if (!runs(p))
        return CYW_E_NOT_RUNNING;
    if (done(cpu))
        return CYW_OK;
    return cyw_bus_result(cyw_r32(BOX(cpu, state)) == CYW_FAULT ? CYW_E_FAULT : CYW_E_BUSY);
}

void cyw_begin(const cyw_program_t *p, uint32_t command, uint32_t a, uint32_t b, uint32_t c,
               uint32_t d) {
    int cpu = p->bt;
    uint32_t t[5] = {command, a, b, c, d};
    cyw_write(BOX(cpu, cmd), t, sizeof t);
    cyw_w32(BOX(cpu, seq), ++calls[cpu].seq);
    calls[cpu].busy = calls[cpu].waits = true;
    calls[cpu].command = command;
    cyw_ring();
}

bool cyw_ready(const cyw_program_t *p) {
    int cpu = p->bt;
    return !runs(p) || done(cpu) || cyw_r32(BOX(cpu, state)) == CYW_FAULT || cyw_chip_reset();
}

static int wait(const cyw_program_t *p, uint32_t ms) {
    int cpu = p->bt;
    if (!runs(p))
        return CYW_E_NOT_RUNNING;
    uint64_t start = time_us_64(), looked = start;
    while (!done(cpu)) {
        uint64_t now = time_us_64();
        bool late = ms && now - start > ms * 1000ull;
        if (late || now - looked > 500) {
            looked = now;
            if (cyw_r32(BOX(cpu, state)) == CYW_FAULT)
                return CYW_E_FAULT;
            if (cyw_chip_reset())
                return CYW_E_RESET;
        }
        if (late)
            return CYW_E_TIMEOUT;
    }
    return CYW_OK;
}

int cyw_wait(const cyw_program_t *p, uint32_t ms) {
    return cyw_bus_result(wait(p, ms));
}

static int finish(const cyw_program_t *p, uint32_t command, uint32_t *result, uint32_t ms) {
    int cpu = p->bt;
    if (runs(p) && !(calls[cpu].waits && calls[cpu].command == command))
        return cyw_bus_result(cyw_r32(BOX(cpu, state)) == CYW_FAULT ? CYW_E_FAULT : CYW_E_NOT_STARTED);
    int e = wait(p, ms);
    uint32_t r = e || !result ? 0 : cyw_r32(BOX(cpu, result));
    e = cyw_bus_result(e);
    if (e)
        return e;
    calls[cpu].waits = false;
    if (result)
        *result = r;
    return CYW_OK;
}

int cyw_finish(const cyw_program_t *p, uint32_t command, uint32_t *result) {
    return finish(p, command, result, *p->timeout_ms);
}

int cyw_call(const cyw_program_t *p, uint32_t command, uint32_t a, uint32_t b, uint32_t c, uint32_t d,
             uint32_t *result, uint32_t ms) {
    int e = cyw_may_call(p);
    if (e)
        return e;
    cyw_begin(p, command, a, b, c, d);
    return finish(p, command, result, ms);
}

void cyw_set_timeout(const cyw_program_t *p, uint32_t ms) {
    *p->timeout_ms = ms;
}

cyw_box_t cyw_box(const cyw_program_t *p) {
    cyw_box_t b;
    cyw_read(cyw_box_at[p->bt], &b, sizeof b);
    return b;
}

// The Bluetooth CPU runs its ROM from power-up. The ROM calls the function pointer BT_HOOK in its
// idle loop when it is not 0; the Bluetooth firmware is started the same way. The loader
// (chip/bt_loader.S) ends the ROM, then the whole RAM is free.
#include "bt_loader.h"

static uint32_t bt_mhz = 48;

static void bt_clock(void) {  // a multiple of the 37.4 MHz crystal
    cyw_w32(CYW_BT_WINDOW + BT_PLL_MULTIPLY, 1u << 24 | (bt_mhz * 655360 + 187) / 374);
    sleep_us(100);
}

int cyw_bt_set_mhz(uint32_t mhz) {
    if (mhz < 24 || mhz > 120)
        return CYW_E_BAD_MHZ;
    if (cyw_bt_owner == CYW_BT_FIRMWARE || cyw_bt_owner == CYW_BT_STARTING)
        return CYW_E_BT_BUSY;
    bool faster = mhz > bt_mhz;
    bt_mhz = mhz;
    if (cyw_bt_owner != CYW_BT_PROGRAM)
        return CYW_OK;
    if (!faster)
        bt_clock();
    cyw_w32(BOX(CYW_BT_CPU, mhz), mhz);  // for cyw_wait_us(), which may be too long but not too short
    if (faster)
        bt_clock();
    return cyw_bus_error();
}

int cyw_bt_run(const cyw_program_t *p) {
    if (p->len > CYW_BT_RAM_BYTES)
        return CYW_E_TOO_BIG;
    if (cyw_bt_owner != CYW_BT_FREE)
        return CYW_E_BT_BUSY;
    cyw_bt_owner = CYW_BT_PROGRAM;
    cyw_box_init(CYW_BT_CPU, bt_mhz, p);
    cyw_write(CYW_BT_WINDOW + CYW_BT_RAM2, bt_loader, sizeof bt_loader);
    cyw_w32(CYW_BT_WINDOW + BT_HOOK, CYW_BT_RAM2 | 1);
    int e = cyw_wait_state(CYW_BT_CPU, CYW_BT_WAITS);
    if (e)
        return e;
    bt_clock();
    cyw_write(CYW_BT_WINDOW + CYW_BT_RAM, p->image, p->len);
    cyw_w32(BOX(CYW_BT_CPU, state), CYW_BT_GO);
    return cyw_wait_state(CYW_BT_CPU, CYW_ALIVE);
}

const char *cyw_strerror(int e) {
    static const char *const s[] = {"ok",
                                    "no free PIO or DMA",
                                    "the chip does not answer",
                                    "chip clock did not start",
                                    "another chip than CYW43439",
                                    "clock out of range",
                                    "the program did not start",
                                    "the program crashed, cyw_print_log() says where, cyw_run() starts it again",
                                    "no answer in time, the program is still busy or hangs",
                                    "the program is too big",
                                    "the Bluetooth CPU keeps its program or firmware until the next cyw_up()",
                                    "WIFI in cyw_add_program() does not fit the library: with it use "
                                    "cyw_wifi, without it cyw_host",
                                    "call cyw43_arch_init() first",
                                    "this program does not run, call cyw_run() first",
                                    "the program still works on the call before",
                                    "outside of the array",
                                    "a chip with another ROM, the radio is not known there",
                                    "the radio did not start, cyw_print_log() says more",
                                    "the radio cannot tune to this frequency",
                                    "wait for a function that was not started, or that was collected",
                                    "the chip does not answer on the bus any more, what was read is wrong; "
                                    "cyw_up() cures it",
                                    "no transmitting on this frequency, only from 2400 to 2483 MHz",
                                    "the chip was reset by its watchdog, cyw_run() starts the program again"};
    _Static_assert(sizeof s / sizeof *s == 1 - CYW_E_RESET, "one text for each cyw_err_t");
    return e <= 0 && e >= CYW_E_RESET ? s[-e] : "unknown";
}
