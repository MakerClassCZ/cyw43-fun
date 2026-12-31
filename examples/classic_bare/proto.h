// The messages a classic Bluetooth device must answer after somebody connects: link management
// (LMP) and the control channel of L2CAP
#pragma once
#include <stdbool.h>
#include "shared.h"

enum { PROTO_MOST = 17 };  // bytes in the smallest data packet (DM1): longest message and answer

extern volatile classic_shared_t *shared;

// Both write the answer to `out`, of PROTO_MOST bytes, and return its length; 0 = no answer.
// lmp_request() sets *end when the other side closes the connection.
uint32_t lmp_request(const uint8_t *in, uint32_t bytes, uint8_t *out, bool *end);
uint32_t l2cap_request(const uint8_t *in, uint32_t bytes, uint8_t *out);
