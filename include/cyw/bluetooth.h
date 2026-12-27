// Runs the vendor Bluetooth firmware on the Bluetooth CPU, with an optional program on the Wi-Fi
// CPU. Link cyw_bluetooth for raw HCI packets or cyw_btstack for BTstack. The firmware is taken
// from your pico-sdk. Wi-Fi is not available.
#pragma once
#include "cyw/host.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { CYW_HCI_COMMAND = 1, CYW_HCI_ACL = 2, CYW_HCI_SCO = 3, CYW_HCI_EVENT = 4 };

// Starts the firmware in about 0.35 s. `buffer` is the address of a packet buffer of CYW_HCI_BYTES
// in Wi-Fi RAM. Reserve it in the chip program with CYW_HCI_BUFFER(name), pass program_name, and
// call this after cyw_run(). Without a chip program, any address can be used.
int cyw_bt_firmware(uint32_t buffer);
int cyw_hci_send(uint8_t type, const void *packet, size_t len);  // waits up to 0.1 s for buffer space
int cyw_hci_recv(uint8_t *type, void *packet,
                 size_t size);  // length, 0 = no packet, negative = error

// ---- Custom packets on the Bluetooth radio ------------------------------------------------------
// Sends and receives 1 Mb/s GFSK packets in the Bluetooth LE format with a chosen access address.
// Call cyw_bt_firmware() first. Cannot be combined with BTstack, because these functions read the
// HCI events.
//
// The implementation uses the LE test mode of the firmware with custom contents. A message is
// repeated until the next cyw_bt_air_send() or cyw_bt_air_stop(): 1600 times per second up to 36
// bytes, 800 times at 60 bytes. The radio is half-duplex. mhz: even values from 2402 to 2480. The
// transmit power is set by the test mode; no way to change it is known. Tested between a Pico W and
// a PicoPad on one desk, see examples/bt_air.
enum { CYW_BT_AIR_MAX = 250 };  // maximum message size in bytes

int cyw_bt_air_send(uint32_t mhz, uint32_t address, const void *data, size_t len);
// Restarting the receiver returns a message that is still being transmitted once more.
int cyw_bt_air_listen(uint32_t mhz, uint32_t address);
// Returns the length of a new message, or CYW_E_TIMEOUT if there is none. Repetitions are filtered
// out: a message is new if its sequence number (one byte, incremented by cyw_bt_air_send()) or its
// contents differ from the previous one. The CRC is checked.
int cyw_bt_air_recv(void *data, size_t size);
int cyw_bt_air_stop(void);
// Enables data whitening for the next send or listen; off by default. Both sides must use the same
// setting. Whitening scrambles the bits, so that repeated bytes do not produce a constant tone.
void cyw_bt_air_whiten(bool on);

// ---- Bluetooth LE advertisements ----------------------------------------------------------------
// Sends and receives standard LE advertisements without BTstack. The three advertising channels are
// 2402, 2426 and 2480 MHz. Tested against a Windows PC and a second board.
struct cyw_bt_adv {
    uint8_t kind;        // 0 = connectable and scannable, 2 = neither, 4 = scan response, 6 = scannable
    bool random;         // address type: random or public
    uint8_t address[6];  // in display order, address[0] first
    uint8_t len, data[31];
};

// Sends advertisements of kind 2 with a random address; the two highest bits of address[0] are set,
// as the standard requires. The packet repeats without a pause, much more often than the standard
// allows. Stop it after a few ms with cyw_bt_air_stop(), continue on the next channel, then pause
// for at least 20 ms, see examples/bt_adv.
int cyw_bt_adv_send(uint32_t mhz, const uint8_t address[6], const void *data,
                    size_t len);  // up to 31 bytes
int cyw_bt_adv_listen(uint32_t mhz);
// Returns an advertisement that differs from the previous one, or CYW_E_TIMEOUT. The radio stores
// only the latest packet, so call it often and expect to miss some.
int cyw_bt_adv_recv(struct cyw_bt_adv *a);

// Requires cyw_btstack. After this call use BTstack normally, starting with
// hci_power_control(HCI_POWER_ON), which calls cyw_bt_firmware(). The library is not thread-safe:
// make other cyw_ calls from the BTstack context or while holding the lock of `context`.
struct async_context;
void cyw_btstack_init(struct async_context *context, uint32_t buffer);
#ifdef __cplusplus
}
#endif
