// CCMP, the AES of WPA2, done by the MAC while a Wi-Fi frame comes in or goes out. The CPU sees
// only the frame that is readable, and encryption costs no time. It works at 96 MHz too.
//
// The frames have a header of 24 bytes (no QoS, no fourth address), then the 8 bytes with their
// number and the key id. The MAC takes the number from there. It does not look for old numbers and
// does not count for you: never send the same number twice with one key.
//
// Receiving works together with cyw_rx.h, so only for frames of more than 512 bytes:
//
//     ... a frame for us, longer than 512 bytes, its first 24 bytes are in the shared memory
//     cyw_ccmp_go_on(key, ofdm);             // instead of cyw_rx_go_on()
//     ... the acknowledgement is loaded, MAC_RX_STATUS says that the frame has ended
//     good = cyw_ccmp_end(MAC_TX_CONTROL_START_M | MAC_TX_CONTROL_CHECKSUM_M);  // sends it if good
//     while (!cyw_rx_there()) ...            // up to 60 us, else cyw_rx_start() again
//     cyw_ccmp_stop();
//
// In the room the content is readable, the number is still before it and the 8 bytes of the proof
// after it. The checksum of the frame no longer fits, and the proof has done its work.
//
// Sending:
//
//     cyw_ccmp_send(key, ofdm);              // before MAC_TX_MOVE
//     ... send the frame with its number and the readable content. MAC_TX_BYTES without the 8
//         bytes of the proof, the MAC adds them; but the length in the PLCP header counts them
//     cyw_ccmp_stop();
#pragma once
#include "cyw_rx.h"

// key: the 16 bytes as they are. ofdm: 6 to 54 Mb/s, false: 1 to 11 Mb/s
void cyw_ccmp_go_on(const uint16_t key[8], bool ofdm);
// answer: for MAC_TX_CONTROL if the proof is right, 0 = do not answer. False: wrong key or changed
bool cyw_ccmp_end(uint32_t answer);
void cyw_ccmp_send(const uint16_t key[8], bool ofdm);
void cyw_ccmp_stop(void);
