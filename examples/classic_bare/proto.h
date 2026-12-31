// The messages a classic Bluetooth device must answer after somebody connects: link management
// (LMP) and the control channel of L2CAP
#pragma once
#include <stdbool.h>
#include "shared.h"

enum {
    PROTO_MOST = 17,  // bytes in the smallest data packet (DM1): longest LMP message and answer
    L2CAP_MOST = 64,  // longest L2CAP frame; longer ones are ignored
};

extern volatile classic_shared_t *shared;

// Both write the answer to `out` and return its length; 0 = no answer. The answer of
// lmp_request() has up to PROTO_MOST bytes, that of l2cap_request() up to L2CAP_MOST.
// lmp_request() sets *end when the other side closes the connection.
uint32_t lmp_request(const uint8_t *in, uint32_t bytes, uint8_t *out, bool *end);
uint32_t l2cap_request(const uint8_t *in, uint32_t bytes, uint8_t *out);
