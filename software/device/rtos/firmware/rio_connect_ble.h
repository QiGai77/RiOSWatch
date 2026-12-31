#pragma once
#include <stdint.h>
// Called only on LVGL/UI owner. No radio callback enters LVGL or application APIs.
struct RioConnectConfig {
 bool (*clock_set)(int64_t,int16_t)=nullptr;
 bool speaker=false;
};
void rio_connect_ui_begin(const RioConnectConfig&);
bool rio_connect_ui_poll(uint32_t now,bool battery_valid,uint8_t battery,int64_t utc,bool speaker_available);
bool rio_connect_ringing(uint32_t now);
void rio_connect_ui_end();
bool rio_connect_ble_active();
