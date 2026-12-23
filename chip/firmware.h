// What we use of the Wi-Fi firmware 7.95.49 (the one of pico-sdk without Bluetooth). Found by reading its code. The
// loader is built only for a firmware with the right fingerprint, see tools/wifi_firmware.py.
#pragma once
#include <stdint.h>

#define FW_LOADER      0x1a00u  // our loader and its mailbox lie over a debug print that nobody needs
#define FW_MAILBOX     0x1b40u
#define FW_LOADER_ON   0x1d1e10adu
#define FW_FREE_LIST   0x16000u  // the heap: address of the first free block { bytes, next }
#define FW_MHZ         82  // measured 81.6

enum { FW_CALL = 1, FW_MALLOC, FW_FREE };

typedef struct {
    uint32_t magic, seq, done, what, arg, result;
} fw_mailbox_t;

#define FW_FUNCTION(type, address, ...) ((type (*)(__VA_ARGS__))((address) | 1))
#define fw_malloc                  FW_FUNCTION(void *, 0x80c0d8, uint32_t)
#define fw_free                    FW_FUNCTION(void, 0x80c0fc, uint32_t)
#define fw_packet_new              FW_FUNCTION(fw_packet_t *, 0x8928fc, uint32_t, uint32_t)  // (heap, bytes)
#define fw_packet_free             FW_FUNCTION(void, 0x80c034, fw_packet_t *)
#define fw_packet_send             FW_FUNCTION(int, 0x83130c, uint32_t, fw_packet_t *, uint32_t)  // (wlc, packet, 0)

typedef struct {
    uint32_t unknown[2];
    uint8_t *data;
    uint16_t bytes;
} fw_packet_t;

typedef int (*fw_to_host_t)(void *from, void *to, fw_packet_t *packet);
#define FW_TO_HOST      (*(fw_to_host_t volatile *)0x15d0c)  // called with every received packet
#define FW_TO_HOST_ROM  0x80f6e1u
#define FW_WL           (*(uint32_t *volatile *)0x15dac)  // [1] -> its word 5 = heap, [2] = wlc
#define FW_BUS_HEADER   4  // bytes before the Ethernet frame of a received packet
