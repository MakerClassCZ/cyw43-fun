#include "cyw_rx.h"

// Some words of ours have to come before each frame, and they are what lets it move: 24 zeros from
// the end of the shared memory. They get to the beginning of the room, and the frame to OFFSET
enum { HEADER_AT = 0x7f4, HEADER_WORDS = 12, OFFSET = CYW_RX_FRAME - 6, PLACES = 16 };
enum { TO_AIR = 0x100, TO_DMA = 0x8300 };  // MAC_CRYPTO

typedef struct {
    uint32_t flags, bytes, at, high;
} place_t;
static place_t ring[PLACES] __attribute__((aligned(sizeof(place_t) * PLACES)));  // all the same room
static uint32_t before;

static uint32_t position(void) {  // in the ring, in bytes
    return REG32(MAC_RX_DMA_STATUS) & (sizeof ring - 1);
}

void cyw_rx_start(void *room, uint32_t bytes) {
    REG32(MAC_RX_DMA) = 0;
    cyw_wait_us(5);
    for (int i = 0; i < PLACES; i++)
        ring[i] = (place_t){i == PLACES - 1 ? 1u << 28 : 0, bytes, (uint32_t)room, 0};
    REG32(MAC_RX_DMA_RING) = (uint32_t)ring;
    REG32(MAC_RX_DMA_RING_HIGH) = 0;
    REG32(MAC_RX_DMA) = MAC_RX_DMA_ON_M | MAC_RX_DMA_NO_PARITY_M | OFFSET << MAC_RX_DMA_OFFSET_S;
    REG32(MAC_RX_DMA_STOP) = ((uint32_t)ring + sizeof ring / 2) & 0xffff;
    for (uint32_t i = 0; i < HEADER_WORDS; i += 2) {
        REG32(MAC_MEM_ADDR) = 0x10000 | (HEADER_AT + i) / 2;
        REG32(MAC_MEM_DATA) = 0;
    }
    REG16(MAC_RX_LONG) = 2;
    REG16(MAC_CRYPTO) = TO_AIR;  // also after a frame that did not come
}

void cyw_rx_go_on(void) {
    REG16(MAC_CRYPTO) = TO_DMA;  // the way to the DMA leads through it
    REG16(MAC_RX_QUEUE) = 2;
}

void cyw_rx_end(void) {
    before = position();
    REG16(MAC_RX_HEADER) = HEADER_AT;
    REG16(MAC_RX_HEADER_WORDS) = HEADER_WORDS;
    REG16(MAC_RX_QUEUE) = 1;
}

bool cyw_rx_there(void) {
    uint32_t now = position();
    if (now == before)
        return false;
    REG16(MAC_CRYPTO) = TO_AIR;
    REG32(MAC_RX_DMA_STOP) = ((uint32_t)ring + (now + sizeof ring / 2) % sizeof ring) & 0xffff;
    return true;
}
