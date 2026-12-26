// Long Wi-Fi frames, straight into your RAM. The MAC puts at most 512 bytes of a frame into the
// shared memory, where the CPU reads them word by word. With these functions the DMA of the MAC
// brings the whole frame, and what is in the shared memory is still there to look at meanwhile.
// It does not decide what a frame is, checks nothing and answers nothing: that is up to you, and
// tests/rx.c is a short example.
//
//     static uint8_t room[CYW_RX_FRAME + 1600] __attribute__((aligned(16)));
//     cyw_radio_start();
//     cyw_rx_start(room, sizeof room);       // once
//     ... a frame is on air, MAC_RX_QUEUE = 0x40, and its first 24 bytes are in the shared memory
//     cyw_rx_go_on();                        // now, at its end it is too late
//     ... MAC_RX_STATUS says that it has ended
//     cyw_rx_end();                          // the DMA begins, 1500 bytes take about 12 us
//     while (!cyw_rx_there()) ...            // up to 60 us, else cyw_rx_start() again
//     MAC_RX_QUEUE = 0x14                    // ready for the next one
//
// An acknowledgement has to begin 10 us after the frame, so before the checksum of a long frame is
// known. Start it when cyw_rx_there() is true, and turn the amplifiers off if the checksum is wrong
// (PHY_TX_GAIN_A and _B = 0). At 160 MHz a frame of 1500 bytes is checked in time for that; at
// 96 MHz it is not. Encrypted frames do not have this problem, see cyw_ccmp.h.
#pragma once
#include "cyw_radio.h"

enum { CYW_RX_FRAME = 44 };  // here the frame begins in the room, 6 bytes before it the PLCP header

// For frames of up to bytes - CYW_RX_FRAME with their checksum. Let no longer ones go on, their
// length is in the PLCP header. The room has to be aligned to 16 bytes
void cyw_rx_start(void *room, uint32_t bytes);
// From here to cyw_rx_there() nothing can be sent, except by cyw_ccmp_end()
void cyw_rx_go_on(void);
void cyw_rx_end(void);
bool cyw_rx_there(void);  // all of it is in the room, and the transmitter is free
