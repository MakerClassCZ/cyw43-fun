#include "cyw_ccmp.h"

enum { PLCP = 6, NUMBER_AT = PLCP + 24, NUMBER = 8, BLOCK = 16 };
enum { TO_AIR = 0x100, OPEN_TO_DMA = 0x8770, SEAL_TO_AIR = 0x1170 };  // MAC_CRYPTO
enum { GO = 0x305, STOP = 0x309, IDLE = 0x300 };                      // MAC_AES_CONTROL

static void load(const uint16_t key[8]) {
    REG16(MAC_KEY_AT) = 0;
    REG16(MAC_AES_NUMBER_AT) = NUMBER_AT;
    REG16(MAC_AES_MODE) = 0x110;
    for (int i = 0; i < 8; i++)
        REG16(MAC_KEY) = key[i];
}

static void go(bool ofdm) {
    REG16(MAC_AES_CONTROL) = ofdm ? GO | MAC_AES_CONTROL_OFDM_M : GO;
}

void cyw_ccmp_go_on(const uint16_t key[8], bool ofdm) {
    uint32_t t = cyw_time_us();
    load(key);
    while (REG16(MAC_RX_BYTES) <= NUMBER_AT + NUMBER + BLOCK && cyw_time_us() - t < 500) {
    }
    REG16(MAC_CRYPTO) = OPEN_TO_DMA;
    go(ofdm);
    REG16(MAC_RX_QUEUE) = 2;
}

bool cyw_ccmp_end(uint32_t answer) {
    // The bit is also clear when the unit never ran, only AES_STATE tells
    bool good = !(REG16(MAC_CRYPTO) & MAC_CRYPTO_WRONG_M) && !REG16(MAC_AES_STATE);
    if (good && answer) {  // before the DMA begins: it needs too long to have the answer wait for it
        uint32_t t = cyw_time_us();
        REG16(MAC_CRYPTO) = TO_AIR;
        REG16(MAC_TX_CONTROL) = answer;
        while (!(REG16(MAC_TX_STATUS) & MAC_TX_STATUS_ON_AIR_M) && cyw_time_us() - t < 25) {
        }
        REG16(MAC_CRYPTO) = OPEN_TO_DMA;
    }
    cyw_rx_end();
    return good;
}

void cyw_ccmp_send(const uint16_t key[8], bool ofdm) {
    cyw_ccmp_stop();
    load(key);
    REG16(MAC_CRYPTO) = SEAL_TO_AIR;
    go(ofdm);
}

void cyw_ccmp_stop(void) {
    REG16(MAC_AES_CONTROL) = STOP;
    REG16(MAC_AES_CONTROL) = IDLE;
    REG16(MAC_CRYPTO) = TO_AIR;
}
