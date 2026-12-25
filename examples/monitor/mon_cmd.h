// Shared by mon.c and main.c; python/cyw.py uses the same numbers.
#pragma once
#include <stdint.h>

enum { MON_OPS = 1024, MON_SAMPLES = 8192 };

typedef struct {
    uint32_t op, address, value;  // the result replaces the value
} mon_op_t;

enum {
    MON_RUN = 1,
    MON_RADIO,
    MON_TUNE,
    MON_GAIN,
    MON_POWER,
    MON_CAPTURE,
    MON_CALL,
    MON_PHY,
    MON_HASH,
    MON_TEMPERATURE
};

enum {
    OP_R32,
    OP_W32,
    OP_R16,
    OP_W16,
    OP_PHY_R,
    OP_PHY_W,
    OP_PHY_M,
    OP_RADIO_R,
    OP_RADIO_W,
    OP_US
};
