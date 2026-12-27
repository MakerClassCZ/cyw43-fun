// Receives long Wi-Fi frames into RAM by DMA. The MAC stores at most 512 bytes of a frame in its
// shared memory, which the CPU reads word by word. These functions transfer the whole frame, while
// its beginning stays readable in shared memory.
// Frame parsing, checksum verification and acknowledgements are left to the caller. tests/rx.c is a
// short example.
//
//     static uint8_t room[CYW_RX_FRAME + 1600] __attribute__((aligned(16)));
//     cyw_radio_start();
//     cyw_rx_start(room, sizeof room);       // once
//     ... a frame is being received, MAC_RX_QUEUE = 0x40, its first 24 bytes are in shared memory
//     cyw_rx_go_on();                        // must be called before the frame ends
//     ... MAC_RX_STATUS reports the end of the frame
//     cyw_rx_end();                          // starts the DMA, about 12 us for 1500 bytes
//     while (!cyw_rx_there()) ...            // up to 60 us; on timeout call cyw_rx_start() again
//     MAC_RX_QUEUE = 0x14                    // ready for the next frame
//
// An acknowledgement must start 10 us after the frame, before the checksum of a long frame is
// known. Start it when cyw_rx_there() returns true, and turn the amplifiers off (PHY_TX_GAIN_A and
// _B = 0) if the checksum is wrong. At 160 MHz a 1500-byte frame can be checked in time, at 96 MHz
// it cannot. Encrypted frames do not have this limitation, see cyw_ccmp.h.
#pragma once
#include "cyw_radio.h"

enum { CYW_RX_FRAME = 44 };  // offset of the frame in the buffer; the PLCP header is 6 bytes before it

// Sets the receive buffer, aligned to 16 bytes. The longest frame, including its checksum, is
// bytes - CYW_RX_FRAME. Check the length in the PLCP header and do not call cyw_rx_go_on() for
// longer frames.
void cyw_rx_start(void *room, uint32_t bytes);
// Passes the current frame to the DMA. Until cyw_rx_there() returns true, only cyw_ccmp_end() can
// transmit.
void cyw_rx_go_on(void);
void cyw_rx_end(void);
bool cyw_rx_there(void);  // the whole frame is in the buffer and the transmitter is available
