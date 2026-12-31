// See proto.h. The device has no services: it tells its name and version, accepts the connection,
// answers an L2CAP echo and refuses everything else, also pairing and encryption.
#include <string.h>
#include "proto.h"

volatile classic_shared_t *shared;

enum {  // LMP messages
    NAME_REQ = 1, NAME_RES = 2, ACCEPTED = 3, NOT_ACCEPTED = 4, CLKOFFSET_REQ = 5, CLKOFFSET_RES = 6,
    DETACH = 7, IN_RAND = 8, AU_RAND = 11, AUTO_RATE = 35, PREFERRED_RATE = 36, VERSION_REQ = 37,
    VERSION_RES = 38, FEATURES_REQ = 39, FEATURES_RES = 40, QUALITY_OF_SERVICE = 41, MAX_SLOT = 45,
    TIMING_ACCURACY_REQ = 47, TIMING_ACCURACY_RES = 48, SETUP_COMPLETE = 49,
    HOST_CONNECTION_REQ = 51, SLOT_OFFSET = 52, SUPERVISION_TIMEOUT = 55, ESCAPE_FIRST = 124,
    ESCAPE_4 = 127, NOT_ACCEPTED_EXT = 2,
};
enum { KEY_MISSING = 0x06, PAIRING_NOT_ALLOWED = 0x18, UNSUPPORTED = 0x1a };  // reasons

uint32_t lmp_request(const uint8_t *in, uint32_t bytes, uint8_t *out, bool *end) {
    if (!bytes)
        return 0;
    uint8_t message = in[0] >> 1, who = in[0] & 1;  // who started the exchange: 0 = the central
    memset(out, 0, PROTO_MOST);
    out[0] = who;
    switch (message) {
    case FEATURES_REQ:  // none of the optional features
        out[0] |= FEATURES_RES << 1;
        return 9;
    case VERSION_REQ:
        out[0] |= VERSION_RES << 1;
        out[1] = 8;                // Bluetooth 4.2
        out[2] = out[3] = 0xff;    // no company
        return 6;
    case NAME_REQ: {  // 14 bytes of the name from a given position
        if (bytes < 2)
            return 0;
        uint32_t length = 0, from = in[1];
        while (length < sizeof shared->name - 1 && shared->name[length])
            length++;
        out[0] |= NAME_RES << 1;
        out[1] = from, out[2] = length;
        for (uint32_t i = 0; i < 14 && from + i < length; i++)
            out[3 + i] = shared->name[from + i];
        return 17;
    }
    case HOST_CONNECTION_REQ:
        out[0] |= ACCEPTED << 1;
        out[1] = message;
        return 2;
    case SETUP_COMPLETE:  // ours too; an exchange of our own
        out[0] = SETUP_COMPLETE << 1 | 1;
        return 1;
    case CLKOFFSET_REQ:
        out[0] |= CLKOFFSET_RES << 1;
        return 3;
    case TIMING_ACCURACY_REQ:
        out[0] |= TIMING_ACCURACY_RES << 1;
        out[1] = 250, out[2] = 10;  // the worst allowed clock: ppm and us
        return 3;
    case DETACH:
        *end = true;
        return 0;
    case NAME_RES: case ACCEPTED: case NOT_ACCEPTED: case CLKOFFSET_RES: case VERSION_RES:
    case FEATURES_RES: case TIMING_ACCURACY_RES: case AUTO_RATE: case PREFERRED_RATE:
    case QUALITY_OF_SERVICE: case MAX_SLOT: case SLOT_OFFSET: case SUPERVISION_TIMEOUT:
        return 0;  // answers and notices
    }
    if (message >= ESCAPE_FIRST) {  // longer message numbers
        if (bytes < 2)
            return 0;
        out[0] |= ESCAPE_4 << 1;
        out[1] = NOT_ACCEPTED_EXT, out[2] = message, out[3] = in[1], out[4] = UNSUPPORTED;
        return 5;
    }
    out[0] |= NOT_ACCEPTED << 1;
    out[1] = message;
    out[2] = message == IN_RAND ? PAIRING_NOT_ALLOWED : message == AU_RAND ? KEY_MISSING : UNSUPPORTED;
    return 3;
}

static uint32_t get16(const uint8_t *p) {
    return p[0] | p[1] << 8;
}

// in: one whole L2CAP frame: length, channel, then on the control channel: code, number, length
uint32_t l2cap_request(const uint8_t *in, uint32_t bytes, uint8_t *out) {
    enum { CONTROL = 1 };
    enum { REJECT = 1, CONNECTION_REQ = 2, CONNECTION_RES = 3, ECHO_REQ = 8, ECHO_RES = 9,
           INFORMATION_REQ = 10, INFORMATION_RES = 11 };
    if (bytes < 8 || bytes > PROTO_MOST || get16(in) != bytes - 4 || get16(in + 2) != CONTROL ||
        get16(in + 6) != bytes - 8)
        return 0;
    uint32_t code = in[4], data = bytes - 8, answer;
    memset(out, 0, PROTO_MOST);
    out[2] = CONTROL, out[5] = in[5];
    if (code == ECHO_REQ) {  // the same data back
        out[4] = ECHO_RES;
        memcpy(out + 8, in + 8, data);
        answer = data;
        shared->echoes++;
    } else if (code == INFORMATION_REQ && data >= 2) {
        out[4] = INFORMATION_RES;
        out[8] = in[8], out[9] = in[9];
        out[10] = 1;  // not supported
        answer = 4;
    } else if (code == CONNECTION_REQ && data >= 4) {
        out[4] = CONNECTION_RES;
        out[10] = in[10], out[11] = in[11];  // the channel of the other side
        out[12] = 2;                         // refused: no such service
        answer = 8;
    } else if (code != REJECT && !(code & 1)) {  // another request
        out[4] = REJECT;                         // not understood
        answer = 2;
    } else {
        return 0;
    }
    out[0] = 4 + answer, out[6] = answer;
    return 8 + answer;
}
