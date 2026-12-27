// SPDX-License-Identifier: MIT
// What the programs print, and where they crashed.
#include <stdio.h>
#include "pico/stdlib.h"
#include "private.h"

uint32_t cyw_log_at[2] = {CYW_LOG_ADDR, CYW_BT_LOG_ADDR};
static uint32_t out[2];  // characters printed so far, compare cyw_log_t.in
static bool crash_told[2];
static int open_line = -1;  // the CPU whose line is not finished

void cyw_log_reset(int cpu) {
    static const cyw_log_t empty;
    cyw_write(cyw_log_at[cpu], &empty, sizeof empty);
    out[cpu] = 0;
    crash_told[cpu] = false;
}

static void end_line(void) {
    if (open_line >= 0)
        putchar('\n');
    open_line = -1;
}

static void print_text(int cpu) {
    char part[64];
    uint32_t in = cyw_r32(cyw_log_at[cpu]);
    while (out[cpu] != in) {
        uint32_t at = out[cpu] % CYW_LOG_BYTES;
        uint32_t n = MIN(MIN(sizeof part, CYW_LOG_BYTES - at), in - out[cpu]);
        cyw_read(cyw_log_at[cpu] + offsetof(cyw_log_t, text) + at, part, n);
        // The program goes on printing: is the part we have read still the old one?
        uint32_t now = cyw_r32(cyw_log_at[cpu]);
        if (now - out[cpu] > CYW_LOG_BYTES) {
            end_line();
            printf("[%s] ... some text lost, call cyw_print_log() more often\n",
                   cyw_running[cpu]->name);
            out[cpu] = now - CYW_LOG_BYTES / 2;
            in = now;
            continue;
        }
        for (uint32_t i = 0; i < n; i++) {
            char c = part[i];
            if (open_line != cpu) {
                end_line();
                printf("[%s] ", cyw_running[cpu]->name);
                open_line = cpu;
            }
            putchar(c);
            if (c == '\n')
                open_line = -1;
        }
        out[cpu] += n;
    }
}

static const cyw_line_t *find_line(const cyw_program_t *p, uint32_t address) {
    if (p->wifi)
        address -= cyw_wifi_base;
    const cyw_line_t *found = NULL;
    uint32_t begin = p->bt ? CYW_BT_RAM : p->wifi ? 0 : 0x400;
    if (address < begin || address >= begin + p->len)
        return NULL;
    for (uint32_t i = 0; i < p->line_count; i++)
        if (p->line_base + p->lines[i].half * 2 <= address)
            found = &p->lines[i];
    return found && found->line ? found : NULL;
}

static void print_place(const cyw_program_t *p, uint32_t address) {
    const cyw_line_t *l = find_line(p, address);
    if (l)
        printf("%s:%u", p->files[l->file], l->line);
    else
        printf("address 0x%lx", (unsigned long)address);
}

// Address where the function around this address starts
static uint32_t function_of(const cyw_program_t *p, uint32_t address) {
    uint32_t start = 0;
    bool known = find_line(p, address);
    if (p->wifi)
        address -= cyw_wifi_base;
    if (known)
        for (uint32_t i = 0; i < p->line_count; i++) {
            uint32_t at = p->line_base + p->lines[i].half * 2;
            if (at <= address && p->lines[i].start)
                start = at;
        }
    return start;
}

static const char *print_caller(const cyw_program_t *p, uint32_t address, const char *text) {
    const cyw_line_t *l = find_line(p, address);
    if (!l || !strcmp(p->files[l->file], "start.c"))
        return text;
    printf("%s%s:%u", text, p->files[l->file], l->line);
    return ", ";
}

static void print_crash(int cpu) {
    cyw_box_t b = cyw_box(cyw_running[cpu]);
    if (b.state != CYW_FAULT)
        return;
    const cyw_program_t *p = cyw_running[cpu];
    uint32_t s = b.fault_status;
    end_line();
    printf("[%s] crashed at ", p->name);
    print_place(p, b.fault_pc);
    if (s & CYW_NULL)
        printf(" or just before: a null pointer, address 0 to 0x7f");
    else if (s & CYW_STACK_FULL)
        printf(" or just before: the stack is full");
    else if (s & 1u << 25)
        printf(": division by zero");
    else if (s & 1u << 24)
        printf(": address not a multiple of 4");
    else if (s & 1u << 9)
        printf(": nothing answers at address 0x%lx", (unsigned long)b.fault_addr);
    else if (s & 1u << 10)
        printf(" or just before: write to an address where nothing answers");
    else if (s & 1u << 8 || s & 7u << 16)
        printf(": not an instruction, a wrong function pointer or an overwritten stack");
    else
        printf(": status 0x%lx", (unsigned long)s);
    // lr says who called this function, or only where this function made its last call
    uint32_t lr = (b.result & ~1u) - 2;
    const char *text = ", called from ";
    if (function_of(p, lr) != function_of(p, b.fault_pc))
        text = print_caller(p, lr, text);
    for (int i = 0; i < 4; i++)
        if (b.arg[i] && b.arg[i] != lr)
            text = print_caller(p, b.arg[i], text);
    // A guard can report so late that the function has already returned to start.c: name the function
    const cyw_line_t *at = find_line(p, b.fault_pc), *call = find_line(p, b.cmd);
    if (at && call && b.seq != b.done && !strcmp(p->files[at->file], "start.c"))
        printf(", in the call of the function at %s:%u", p->files[call->file], call->line);
    putchar('\n');
    crash_told[cpu] = true;
}

void cyw_print_log(void) {
    if (cyw_chip_reset())
        return;  // the log is gone
    for (int cpu = 0; cpu < 2; cpu++) {
        if (!cyw_running[cpu])
            continue;
        print_text(cpu);
        if (!crash_told[cpu])
            print_crash(cpu);
    }
}

void cyw_check(int err) {
    while (err) {
        cyw_print_log();
        end_line();
        printf("cyw43-fun: %s\n", cyw_strerror(err));
        sleep_ms(1000);
        // Once more from the start: the terminal may have been opened just now
        for (int cpu = 0; cpu < 2; cpu++) {
            crash_told[cpu] = false;
            if (cyw_running[cpu]) {
                uint32_t in = cyw_r32(cyw_log_at[cpu]);
                out[cpu] = in > CYW_LOG_BYTES ? in - CYW_LOG_BYTES : 0;
            }
        }
    }
}
