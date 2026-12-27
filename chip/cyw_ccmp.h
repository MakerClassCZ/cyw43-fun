// Hardware CCMP (WPA2 AES) encryption and decryption in the MAC, performed while a Wi-Fi frame is
// received or transmitted. It takes no CPU time and works at 96 MHz.
//
// Frames must have a 24-byte header (no QoS, no fourth address) followed by the 8-byte CCMP header
// with the packet number and key ID. The MAC reads the packet number from there, but neither
// detects replays nor increments it. Never send two frames with the same packet number and key.
//
// Receiving requires cyw_rx.h, so it works only for frames longer than 512 bytes:
//
//     ... a frame for this device, longer than 512 bytes, its first 24 bytes are in shared memory
//     cyw_ccmp_go_on(key, ofdm);             // instead of cyw_rx_go_on()
//     ... the acknowledgement is loaded, MAC_RX_STATUS reports the end of the frame
//     good = cyw_ccmp_end(MAC_TX_CONTROL_START_M | MAC_TX_CONTROL_CHECKSUM_M);  // sends it if valid
//     while (!cyw_rx_there()) ...            // up to 60 us; on timeout call cyw_rx_start() again
//     cyw_ccmp_stop();
//
// The buffer then contains the CCMP header, the decrypted payload and the 8-byte MIC, which has
// already been verified. The frame checksum no longer matches.
//
// Sending:
//
//     cyw_ccmp_send(key, ofdm);              // before MAC_TX_MOVE
//     ... send the frame with its CCMP header and plaintext payload. The MAC appends the 8-byte MIC:
//         exclude it from MAC_TX_BYTES, but include it in the length in the PLCP header
//     cyw_ccmp_stop();
#pragma once
#include "cyw_rx.h"

// key: 16 bytes in their original order. ofdm: true for 6 to 54 Mb/s, false for 1 to 11 Mb/s
void cyw_ccmp_go_on(const uint16_t key[8], bool ofdm);
// answer: value written to MAC_TX_CONTROL if the MIC is valid, 0 = no acknowledgement. Returns
// false if the MIC is invalid (wrong key or modified frame).
bool cyw_ccmp_end(uint32_t answer);
void cyw_ccmp_send(const uint16_t key[8], bool ofdm);
void cyw_ccmp_stop(void);
