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

// cyw_btstack. Afterwards use BTstack as usual, starting with hci_power_control(HCI_POWER_ON);
// cyw_bt_firmware() is called from there. The library has no locks: make your other cyw_ calls
// where BTstack runs, or hold the lock of the context.
struct async_context;
void cyw_btstack_init(struct async_context *context, uint32_t buffer);
#ifdef __cplusplus
}
#endif
