// Plays 8-bit sound on a pin with PWM and DMA
#pragma once
#include <stdbool.h>
#include <stdint.h>

void player_start(uint32_t pin, uint32_t rate);
void player_add(const uint8_t *samples, uint32_t count);
void player_clear(void);          // silence until the next samples
void player_switch(bool on);      // the pin; on after player_start()
int32_t player_waiting_ms(void);  // sound added and not yet played
extern uint32_t player_skips;     // how often the sound ran out or came too fast
