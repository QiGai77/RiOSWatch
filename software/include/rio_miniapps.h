#pragma once
#include "lvgl.h"
#include "rio_miniapp_core.h"
using RioMiniBack=void(*)(void*);
bool rio_miniapps_configure(const RioMiniConfig&);
void rio_miniapps_reset();
bool rio_miniapps_offer(const uint8_t*,size_t);
void rio_miniapps_enter(RioMiniBack,void*);
void rio_miniapps_leave();
bool rio_miniapps_back();
lv_obj_t* rio_miniapps_create(lv_obj_t*);
void rio_miniapps_refresh(lv_obj_t*);
uint8_t rio_miniapps_count();
bool rio_miniapps_counter(const char* id,uint32_t* value);
