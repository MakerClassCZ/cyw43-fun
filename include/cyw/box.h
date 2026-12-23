// Memory layout shared by the program in the chip and the host. One file, so the two sides cannot
// disagree.
#pragma once
#include <stdint.h>
#define CYW_RAM_BYTES 0x80000u  // 512 KB, address 0 of the chip
#define CYW_BOX_ADDR                                                                               \
    0xc0u  // after the 48 vectors; 0x100-0x3ff belongs to the chip's ROM, programs start at 0x400
// The Bluetooth CPU: its mailbox is at the top of the same RAM, because the host cannot read the
// RAM of the Bluetooth CPU reliably while that CPU works
#define CYW_BT_BOX_ADDR 0x7ffc0u
#define CYW_BT_WINDOW                                                                              \
    0x19000000u  // address in the Bluetooth CPU + this = address for the host and the Wi-Fi CPU
#define CYW_BT_RAM       0x200000u  // 128 KB for the program
#define CYW_BT_RAM_BYTES 0x20000u
#define CYW_BT_RAM2                                                                                \
    0xd8000u  // 32 KB more; the loader sits in its first 256 bytes until the program runs
#define CYW_BT_SEES  0x680000u  // address in the Wi-Fi RAM + this = address for the Bluetooth CPU
#define CYW_BT_MHZ   48
// What the programs print, one ring for each CPU, below the mailbox of the Bluetooth CPU
#define CYW_LOG_ADDR 0x7f7c0u
#define CYW_BT_LOG_ADDR 0x7fbc0u
#define CYW_LOG_BYTES   0x3fcu
#define CYW_RAM_TOP     CYW_LOG_ADDR  // the stack of a program on the Wi-Fi CPU starts here
#define CYW_ALIVE       0xC43A11FEu
#define CYW_FAULT       0xC43DEADu
#define CYW_NULL        0x80000000u   // in fault_status
#define CYW_STACK_FULL  0x40000000u
#define CYW_BT_WAITS    0xC43B7000u  // the loader has the Bluetooth CPU and waits for
#define CYW_BT_GO       0xC43B7001u
#define CYW_HCI_BYTES   0x2010u  // packet buffer of the Bluetooth firmware, see bluetooth.h

typedef struct {
    uint32_t state;  // CYW_ALIVE, CYW_FAULT, or 0 while starting
    uint32_t fault_pc, fault_status,
        fault_addr;      // valid with CYW_FAULT; status is the CFSR of the Cortex-M3
    uint32_t mhz;        // CPU clock, written by the host before the start
    uint32_t seq, done;  // the host raises seq to send a command, the chip copies it to done
    uint32_t cmd, arg[4], result;
    // after a crash: arg = calls found on the stack, nearest first, result = lr
    uint32_t beat;     // grows with every pass of the main loop
    uint32_t user[2];  // free for the program
} cyw_box_t;

typedef struct {
    uint32_t in;  // characters printed so far; the next one goes to text[in % CYW_LOG_BYTES]
    char text[CYW_LOG_BYTES];
} cyw_log_t;
