// Memory layout shared by chip programs and the host
#pragma once
#include <stdint.h>
#define CYW_RAM_BYTES 0x80000u  // 512 KB, address 0 of the chip
#define CYW_BOX_ADDR                                                                               \
    0xc0u  // after the 48 vectors; 0x100-0x3ff is reserved for the chip ROM, programs start at 0x400
// The mailbox of the Bluetooth CPU is at the top of the Wi-Fi RAM, because the host cannot reliably
// read Bluetooth RAM while that CPU runs
#define CYW_BT_BOX_ADDR 0x7ffc0u
#define CYW_BT_WINDOW                                                                              \
    0x19000000u  // Bluetooth CPU address + this = address for the host and the Wi-Fi CPU
#define CYW_BT_RAM       0x200000u  // 128 KB for the program
#define CYW_BT_RAM_BYTES 0x20000u
#define CYW_BT_RAM2                                                                                \
    0xd8000u  // additional 32 KB; the loader uses the first 256 bytes until the program starts
#define CYW_BT_SEES  0x680000u  // Wi-Fi RAM address + this = address for the Bluetooth CPU
// Log ring buffers, one per CPU, below the mailbox of the Bluetooth CPU
#define CYW_LOG_ADDR 0x7f7c0u
#define CYW_BT_LOG_ADDR 0x7fbc0u
#define CYW_LOG_BYTES   0x3fcu
#define CYW_RAM_TOP     CYW_LOG_ADDR  // initial stack pointer of programs on the Wi-Fi CPU
#define CYW_ALIVE       0xC43A11FEu
#define CYW_FAULT       0xC43DEADu
#define CYW_NULL        0x80000000u   // in fault_status
#define CYW_STACK_FULL  0x40000000u
#define CYW_BT_WAITS    0xC43B7000u  // the loader controls the Bluetooth CPU and waits for CYW_BT_GO
#define CYW_BT_GO       0xC43B7001u
#define CYW_HCI_BYTES   0x2010u  // packet buffer of the Bluetooth firmware, see bluetooth.h

typedef struct {
    uint32_t state;  // CYW_ALIVE, CYW_FAULT, or 0 while starting
    uint32_t fault_pc, fault_status,
        fault_addr;      // valid with CYW_FAULT; status is the Cortex-M3 CFSR
    uint32_t mhz;        // CPU clock, written by the host before start
    uint32_t seq, done;  // the host increments seq to send a command, the chip copies it to done
    uint32_t cmd, arg[4], result;
    // after a crash: arg = return addresses found on the stack, innermost first, result = lr
    uint32_t beat;     // incremented by every iteration of the main loop
    uint32_t user[2];  // available to the program
} cyw_box_t;

typedef struct {
    uint32_t in;  // total characters written; the next one goes to text[in % CYW_LOG_BYTES]
    char text[CYW_LOG_BYTES];
} cyw_log_t;
