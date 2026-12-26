// WPA2 with a password, the side of the client: the four messages that make the keys, a new key for
// the frames to everybody from time to time, and what the chip does not do of the encryption: it
// opens only long frames. Works with the Mbed TLS of pico-sdk
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { CCMP_HEAD = 8, CCMP_PROOF = 8 };  // bytes a frame gets before and after its content
extern uint32_t wpa_wrong, wpa_old;      // frames thrown away: wrong proof, a number that was there

void wpa_password(const char *network, const char *password);  // takes up to 1 s
// Before every try to join. rsn: what we ask for, the same as in the request to join
void wpa_begin(const uint8_t ap[6], const uint8_t me[6], const uint8_t rsn[22]);
extern bool wpa_ready;  // the keys are there

// A message about keys, from the version on. Puts the answer into out (room for 256 bytes) and
// returns its length, 0 = none. new_keys: call wpa_install() after the answer is sent
int wpa_message(const uint8_t *in, uint32_t bytes, uint8_t *out, bool *new_keys);
void wpa_install(void);
const uint8_t *wpa_key(void);  // for the chip, 16 bytes

// f: a frame with 24 bytes of header, room for CCMP_HEAD and n bytes of content. Makes it ready for
// the chip, which encrypts it, and returns all its bytes
uint32_t wpa_seal(uint8_t *f, uint32_t n);
// opened: the chip did it, only the number is left to look at. Returns the bytes of the content,
// which begins at f + 24 + CCMP_HEAD, or -1
int wpa_open(uint8_t *f, uint32_t bytes, bool opened);
