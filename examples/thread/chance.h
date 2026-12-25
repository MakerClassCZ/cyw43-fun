#pragma once
#include <stdbool.h>

// Once, while the radio receives, before OpenThread starts. false = a source does not look like
// chance, try again
bool chance_start(void);
