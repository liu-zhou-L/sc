#pragma once
#include "sdkconfig.h"
#include "smoke.h"
void display_init(void);
#if BUILD_GATEWAY || CONFIG_PARTICLE_MAX30102
void display_region(int x, int y, int w, int h, const void *pixels);
#else
void display_update(const smoke_sample_t *sample);
#endif
