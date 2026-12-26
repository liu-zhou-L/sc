#pragma once
#include <stdint.h>

// Feed every 100 Hz IR reading. Zero means no usable estimate.
unsigned pulse_push(uint32_t ir);
void pulse_reset(void);
