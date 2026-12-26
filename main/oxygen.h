#pragma once
#include <stdint.h>

void oxygen_reset(void);
// 100 Hz paired ADC samples. Zero means no reliable estimate.
unsigned oxygen_push(uint32_t red, uint32_t ir, unsigned bpm);
