#pragma once
#include <stdint.h>
#include <stdbool.h>
enum class RioDisplayMode:uint8_t {Active,Dim,Aod,Off};
struct RioPowerConfig {uint32_t dim_after_ms=15000,aod_after_ms=30000,off_after_ms=120000;uint8_t dim_pct=25,aod_pct=8;bool aod_enabled=false;};
struct RioPowerDecision {RioDisplayMode mode;uint8_t brightness_pct;bool wake_panel;};
struct RioPowerStats {uint64_t active_ms,dim_ms,aod_ms,off_ms,measured_uwh,measured_uah;uint32_t valid_intervals,gap_intervals;};
struct RioPowerController {RioPowerConfig config{};uint32_t last_tick=0,last_input=0,last_meter=0;RioDisplayMode mode=RioDisplayMode::Active;bool initialized=false,meter_initialized=false;uint16_t last_mv=0,last_ma=0;uint64_t uwh_numer_remainder=0,uah_numer_remainder=0;RioPowerStats stats{};};
bool rio_power_init(RioPowerController*,const RioPowerConfig&,uint32_t);
RioPowerDecision rio_power_tick(RioPowerController*,uint32_t,bool user_activity,bool critical_awake,uint8_t user_brightness);
void rio_power_meter(RioPowerController*,uint32_t,bool valid,uint16_t millivolts,uint16_t milliamps);
struct RioSleepGate {bool physical_confirm,workers_drained,peripherals_quiescent,network_disconnected,alarm_wake_checked,ota_pending;uint64_t timer_us;};
bool rio_power_sleep_allowed(const RioSleepGate&);
