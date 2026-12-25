// The memory that the Pico and the tunnel in the Wi-Fi chip share.
#pragma once
#include <stdint.h>
#define CONNS      2     // connections at a time, about 32 KB of the chip each; 3 do not fit
#define ROOTS      3     // different roots one handshake may ask for
#define KEY_BYTES  600   // a public key, RSA with 4096 bits has 550
#define TX_BYTES   1024  // BearSSL wants a power of two
#define SEED_BYTES 192   // bits of an oscillator, far more than the 256 good ones that are needed

enum { T_NOTHING, T_OPEN, T_CLOSE };  // want

enum { T_FREE, T_DNS, T_CONNECT, T_WAIT, T_HANDSHAKE, T_READY, T_CLOSING, T_ENDED };  // state

enum {
    E_OK,
    E_DNS = -100,
    E_MEM,
    E_TLS,
    E_SEED,
    E_CUT
};  // or an err_t of lwIP. E_CUT: ended without the TLS goodbye

typedef struct {
    uint32_t ip, mask, gw, dns;
    uint32_t port;
    uint32_t days,
        secs;  // the time, for the certificates; days = 0: not known, their dates are not checked
    uint32_t trust;  // which set of roots the Pico answers with; an old session goes on only with
                     // the same
    uint32_t resume;
    uint8_t mac[8], seed[SEED_BYTES];  // the seed is erased after use
    char host[128], sni[128];
} open_t;

// Written by the chip, read by the Pico in one go
typedef struct {
    uint32_t state;
    int32_t err;
    uint32_t tls_err;
    uint32_t rx_seq, rx_at,
        rx_len;       // plain text to read; stays until the Pico writes rx_seq to rx_ack
    uint32_t tx_ack;  // = tx_seq: the text in tx[] was taken
    uint32_t ask_seq,
        ask_index;    // wants the public key of the root with this name, the first, second ...
    uint8_t ask[32];  // SHA-256 of its DER name
    uint32_t resumed, suite, ms_dns, ms_connect, ms_tls;
} status_t;

// Written by the Pico
typedef struct {
    uint32_t want, rx_ack, tx_len, tx_seq;
    uint32_t key_seq, key_len;  // answer to ask_seq: shared.key[] is filled, 0 bytes = no such root
} control_t;

typedef struct {
    uint32_t stack_left, lwip_assert, lost, loops;
} health_t;

typedef struct {
    uint32_t version;  // of this file, and the number of connections in the upper half
    health_t health;
    volatile status_t status[CONNS];
    volatile control_t control[CONNS];
    open_t open[CONNS];
    uint8_t tx[CONNS][TX_BYTES];
    uint8_t key[KEY_BYTES];  // SubjectPublicKeyInfo in DER
} shared_t;

#define TUNNEL_VERSION (1 | CONNS << 16)
