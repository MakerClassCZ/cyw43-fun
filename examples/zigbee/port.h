// The radio and the flash for avr-zigbee
#pragma once
#include <stdint.h>

void port_start(void);
void port_only(uint32_t channel);  // the stack may not send on any other one; 0 = all allowed
uint32_t port_counter(void);       // frame counters below this may have been used
void port_print(void);
