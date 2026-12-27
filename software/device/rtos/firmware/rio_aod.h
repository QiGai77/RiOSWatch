#pragma once
#include <stdint.h>
#include <stdbool.h>
using RioAodWake=void(*)(void*);
// UI task only. Minimal actual LVGL clock, no data secretly copied; touch wakes.
bool rio_aod_update(bool visible,const char* hhmm,uint32_t minute,RioAodWake,void*);
