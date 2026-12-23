// For the files that tools/chip_build.py makes, and for special needs. Not needed in a normal project.
#pragma once
#include <string.h>
#include "cyw/box.h"
#include "cyw/host.h"
#ifdef __cplusplus
extern "C" {
#endif

// ---- For special needs --------------------------------------------------------------------------

// Commands with numbers of your own, below 0x400, for cyw_command() in the program, instead of
// CYW_CALL(). timeout_ms 0 = no limit.
int cyw_call(const cyw_program_t *program, uint32_t command, uint32_t a, uint32_t b, uint32_t c,
             uint32_t d, uint32_t *result, uint32_t timeout_ms);

// The state of a program, see box.h
cyw_box_t cyw_box(const cyw_program_t *program);

// An image without cyw_run(): stop the Wi-Fi CPU, write the image to address 0, start it as cyw_image
void cyw_halt(void);
int cyw_go(void);
extern const cyw_program_t cyw_image;

// ---- For the generated files --------------------------------------------------------------------

typedef struct {
    uint32_t half : 18, start : 1, file : 13;  // (address - line_base) / 2, a function starts
                                               // here, index into files
    uint16_t line;
} __attribute__((packed)) cyw_line_t;

struct cyw_program {
    const void *image;
    uint32_t len;
    bool bt, wifi;
    const char *name;
    uint32_t *timeout_ms;
    const char *const *files;
    const cyw_line_t *lines;
    uint32_t line_count, line_base;
    // With WIFI. Offsets from the start of the program; the words in moved[] get its address added
    uint32_t total, box, log, move_count;
    const uint16_t *moved;
    // Not in the memory but in a file: gives the next bytes of the image, false = cannot. Only with WIFI
    bool (*read)(void *to, uint32_t bytes);
};

// A call: cyw_may_call(), cyw_put() the arguments, cyw_begin(), cyw_finish(), cyw_get() the results and cyw_bus_result().
// `at` is the address in the program, with WIFI from its start.
int cyw_may_call(const cyw_program_t *program);
void cyw_begin(const cyw_program_t *program, uint32_t command, uint32_t a, uint32_t b, uint32_t c,
               uint32_t d);
int cyw_finish(const cyw_program_t *program, uint32_t command, uint32_t *result);
uint32_t cyw_address(const cyw_program_t *program, uint32_t at);
void cyw_put(const cyw_program_t *program, uint32_t at, const void *from, size_t bytes);
int cyw_bus_result(int e);  // e, or CYW_E_BUS if an access failed since the last look
void cyw_get(const cyw_program_t *program, uint32_t at, void *to, size_t bytes);

// Variables made with CYW_SHARED(): `count` elements from `first`, of an array with `length`
int cyw_get_items(const cyw_program_t *program, uint32_t at, uint32_t size, uint32_t length,
                  uint32_t first, uint32_t count, void *to);
int cyw_put_items(const cyw_program_t *program, uint32_t at, uint32_t size, uint32_t length,
                  uint32_t first, uint32_t count, const void *from);

// Queues made with CYW_QUEUE(): returns how many items it took, or an error
int cyw_pop_items(const cyw_program_t *program, uint32_t at, uint32_t size, uint32_t length, void *to,
                  uint32_t most);

static inline uint32_t cyw_float_bits(float f) {
    uint32_t bits;
    memcpy(&bits, &f, 4);
    return bits;
}

static inline float cyw_bits_float(uint32_t bits) {
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
#ifdef __cplusplus
}
#endif
