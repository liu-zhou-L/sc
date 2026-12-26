#pragma once
#include "smoke.h"
void physio_start(void);
void physio_optical(const smoke_sample_t *sample,unsigned spo2,unsigned bpm);
void physio_display(const smoke_sample_t *sample,unsigned spo2,unsigned bpm,int ecg,unsigned leads);
