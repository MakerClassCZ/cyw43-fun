#pragma once
#include <stdbool.h>
#include <stdint.h>

// Once, while the radio receives. false = a source does not look like chance, try again
bool chance_start(void);
void chance_get(uint8_t *to, uint32_t n);
