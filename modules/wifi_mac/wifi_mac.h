// SPDX-License-Identifier: MIT
// The Wi-Fi modem of the chip driven from its registers, without firmware and without microcode:
// what examples/espnow_bare, examples/wifi_bare and examples/motion have in common. A frame to send
// lies in the sample memory, a received one comes into the shared memory of the MAC. All of it is
// inline, because the acknowledgement must be ready 10 us after the frame.
//     cyw_add_program(... INCLUDES ${CYW_ROOT}/modules/wifi_mac RADIO)
#pragma once
#include "cyw_radio.h"

// After cyw_radio_start(). Sending also needs MAC_CRYPTO = 0x100 or cyw_ccmp.h
static inline void mac_setup(void) {
    REG32(MAC_CONTROL) = 0x04000400 | MAC_CONTROL_SHARED_M;
    REG16(MAC_RX_EXPECT) = 0;
}

static inline void mac_timing(void) {
    REG16(MAC_TX_AUX) = 0xc0;
    REG16(MAC_IFS_CONTROL) = 0x0f07;
    REG16(MAC_EIFS) = 42 * 8;  // 50 us between frames
    REG16(MAC_BACKOFF_CONTROL) = MAC_BACKOFF_CONTROL_ON_M;
}

// ---- transmitter -------------------------------------------------------------------------------

// w: the PLCP header and the frame without its checksum, to byte `at` of the sample memory
static inline void mac_put(uint32_t at, const uint32_t *w, uint32_t bytes) {
    // not cyw_radio_play_load(): that ends a capture, and with it the way to the transmitter
    for (uint32_t i = 0; i < bytes; i += 4) {
        REG32(MAC_SAMPLE_ADDR) = at + i;
        REG32(MAC_SAMPLE_DATA) = *w++;
    }
}

// rate: MAC_TX_OFDM. From now on only MAC_TX_CONTROL is missing
static inline void mac_ready(uint32_t at, uint32_t bytes, bool ofdm, uint32_t rate) {
    REG16(MAC_TX_CONTROL) = 0;
    REG16(MAC_TX_MOVE) = 0;
    REG16(MAC_TX_RATE) = ofdm ? 0x41 : 0x40;
    REG16(MAC_TX_OFDM) = rate;
    REG16(MAC_TX_FROM) = at / 4;
    REG16(MAC_TX_BYTES) = bytes;
    REG16(MAC_TX_MOVE) = 0x826;
}

// Waits until the frame is over, at most `longest` us. False = it did not get on air within `us`
static inline bool mac_on_air(uint32_t us, uint32_t longest) {
    uint32_t t = cyw_time_us();
    while (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
        if (cyw_time_us() - t > us) {
            REG16(MAC_TX_CONTROL) = 0;
            if (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M))
                return false;
        }
    while (REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M && cyw_time_us() - t < longest) {
    }
    return true;
}

// A random number of free slots to wait, so that two devices do not start at once. It is drawn after
// a frame of ours and counts while the next one is prepared, or when the channel was busy. The range
// doubles with each try
static inline void mac_backoff(uint32_t k) {
    REG16(MAC_BACKOFF) = cyw_cycles() >> 3 & ((16u << (k < 6 ? k - 1 : 5)) - 1);
}

// ---- receiver ----------------------------------------------------------------------------------

static inline void mac_drop(void) {  // makes room for the next frame
    REG16(MAC_RX_QUEUE) = 0x14;
    for (int i = 0; i < 200 && REG16(MAC_RX_QUEUE) & 4; i++) {
    }
}

// p: the PLCP header. Its first byte is not enough: 12 Mb/s with some lengths looks like 1 Mb/s
static inline bool mac_is_ofdm(const uint8_t *p) {
    return !(p[2] >> 2 | p[3] | p[4] | p[5]);  // the others have their time and a checksum there
}
