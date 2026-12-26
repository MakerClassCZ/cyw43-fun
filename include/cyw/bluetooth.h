// Bluetooth without Wi-Fi: the official Bluetooth firmware on the Bluetooth CPU, your own program
// (or nothing) on the Wi-Fi CPU. Link cyw_bluetooth for HCI packets, or cyw_btstack for the whole
// BTstack. The firmware comes from your copy of pico-sdk.
#pragma once
#include "cyw/host.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { CYW_HCI_COMMAND = 1, CYW_HCI_ACL = 2, CYW_HCI_SCO = 3, CYW_HCI_EVENT = 4 };

// Starts the firmware, about 0.35 s. The packets go through CYW_HCI_BYTES of the Wi-Fi RAM at
// `buffer`: reserve them in the chip program with CYW_HCI_BUFFER(name) and pass program_name. Call
// it after cyw_run() of that program. Without a program any address does.
int cyw_bt_firmware(uint32_t buffer);
int cyw_hci_send(uint8_t type, const void *packet, size_t len);  // waits up to 0.1 s for room
int cyw_hci_recv(uint8_t *type, void *packet,
                 size_t size);  // length, 0 = nothing there, below 0 = error

// ---- Own packets on the Bluetooth radio
// ----------------------------------------------------------- After cyw_bt_firmware(), without
// BTstack (these calls read the HCI events themselves). The radio sends 1 Mb/s GFSK packets as
// Bluetooth LE does, with an access address of your choice. It is the test mode of the firmware
// with other contents: the message is sent again and again, 1600 times a second up to 36 bytes and
// 800 times at 60, until the next cyw_bt_air_send() or cyw_bt_air_stop(). One radio: it sends or it
// listens. mhz: 2402 to 2480, even. The power is the one of the firmware's test; no way to set it
// was found. Tested between a Pico W and a PicoPad on one desk, see examples/bt_air.
enum { CYW_BT_AIR_MAX = 250 };  // bytes in a message

int cyw_bt_air_send(uint32_t mhz, uint32_t address, const void *data, size_t len);
// After a new cyw_bt_air_listen() a message that is still on the air comes once more.
int cyw_bt_air_listen(uint32_t mhz, uint32_t address);
// A message not returned before: its length. CYW_E_TIMEOUT = no new one. A message is new when its
// number (one byte, counted up by cyw_bt_air_send()) or its text differs from the one before, so
// each message comes once however often it was sent. The CRC is checked.
int cyw_bt_air_recv(void *data, size_t size);
int cyw_bt_air_stop(void);
// Whitening for the next send or listen, off at first; both sides need the same. It mixes the bits
// so that a message of many equal bytes does not become a long tone.
void cyw_bt_air_whiten(bool on);

// ---- Bluetooth LE advertisements on the same radio
// -------------------------------------------------- Ordinary devices hear these, and you hear
// theirs, without BTstack. MHz of the three advertising channels: 2402, 2426, 2480. Tested against
// the Bluetooth of a Windows PC and of a second board.
struct cyw_bt_adv {
    uint8_t
        kind;  // 0 = can be connected and scanned, 2 = neither, 4 = answer to a scan, 6 = scanned
    bool random;         // kind of the address: random or public
    uint8_t address[6];  // as it is printed, address[0] first
    uint8_t len, data[31];
};

// Kind 2 with a random address; the two highest bits of address[0] are set, as the standard wants.
// It repeats without a pause, much more often than a device may: stop it after a few ms with
// cyw_bt_air_stop(), go to the next channel, then pause (20 ms or more), see examples/bt_adv.
int cyw_bt_adv_send(uint32_t mhz, const uint8_t address[6], const void *data,
                    size_t len);  // to 31 bytes
int cyw_bt_adv_listen(uint32_t mhz);
// One that is not the same as the last one returned, or CYW_E_TIMEOUT. The radio keeps only the
// newest packet: call it often, and expect to miss some.
int cyw_bt_adv_recv(struct cyw_bt_adv *a);

// cyw_btstack. Afterwards use BTstack as usual, starting with hci_power_control(HCI_POWER_ON);
// cyw_bt_firmware() is called from there. The library has no locks: make your other cyw_ calls
// where BTstack runs, or hold the lock of the context.
struct async_context;
void cyw_btstack_init(struct async_context *context, uint32_t buffer);
#ifdef __cplusplus
}
#endif
