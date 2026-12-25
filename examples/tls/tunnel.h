// TLS tunnels in the Wi-Fi chip, from the side of the Pico. Nothing here waits for the network.
// Call tunnel_status() or tunnel_read() often while a tunnel opens: the chip asks for root
// certificates then.
#pragma once
#include <stdbool.h>
#include "cyw/program.h"
#include "protocol.h"

typedef struct {
    const char *host, *sni;  // sni: the name in the certificate if it is another one, or NULL
    uint16_t port;
    bool resume;     // may go on with an old session, much faster
    uint32_t time;   // Unix time, 0 = not known, then the dates of the certificates are not checked
    uint32_t trust;  // another number for each set of roots
} tunnel_options_t;

int tunnel_begin(const cyw_program_t *program, uint32_t shared_offset);  // after the chip is on
bool tunnel_alive(void);

// Gives the number of the tunnel, or -1: all are in use, or the oscillator is stuck
int tunnel_open(const tunnel_options_t *o);
int tunnel_status(int t, status_t *s);
int tunnel_write(int t, const void *from, uint32_t bytes);  // bytes taken, 0 = not now, -1 = ended
int tunnel_read(int t, void *to, uint32_t bytes);           // bytes, 0 = nothing yet, -1 = ended
void tunnel_close(int t);                                   // sends what was written, then ends

// Both also when it has ended, then the call tells it
enum { TUNNEL_CAN_READ = 1, TUNNEL_CAN_WRITE = 2 };

int tunnel_ready(int t);
int tunnel_health(health_t *h);

// You write this. The public key (SubjectPublicKeyInfo, DER) of a root you trust, by the SHA-256 of
// its DER name. index 1, 2 ... = the next one with the same name. Returns its length, 0 = none
uint32_t tunnel_root(int t, const uint8_t name[32], uint32_t index, const uint8_t **key);
