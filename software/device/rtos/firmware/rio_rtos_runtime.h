#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "rio_device_port.h"
#include "rio_esp_gateway.h"
#include "rio_voice.h"
#include "rio_local_music.h"
#include "rio_board_bsp.h"
#include "rio_daily.h"
#include "rio_power.h"
#include "rio_esp_gnss.h"

// ESP32-S3 FreeRTOS integration. Board BSP initializes physical display/touch/I2S/PMIC.
// Call start once before posting events; config/calibration buffers must live for firmware lifetime.
enum class RioInputKind:uint8_t { CrownClick, CrownTurn, Plus, Minus, Ptt, Wake };
struct RioInputEvent { RioInputKind kind; int16_t value; };
struct RioSensorSample {
 bool battery_valid; uint8_t battery; bool awake;
 RioLocalSensors local; // actual acquisition only
 bool power_valid;uint16_t battery_mv,discharge_ma;
};
struct RioUtcSample { int64_t utc_seconds; int16_t offset_minutes; };
enum class RioPrefsLoad:uint8_t { Missing, Read, Invalid, IoError };
using RioClockRead=bool(*)(void*,RioUtcSample*);
using RioSettingsLoad=RioPrefsLoad(*)(void*,uint8_t*,size_t);
using RioSettingsSave=bool(*)(void*,const uint8_t*,size_t);
using RioPanelOutput=bool(*)(void*,bool awake,uint8_t brightness_pct);
using RioAlertOutput=bool(*)(void*,bool sound_on,bool vibration_on);
// read_clock, read_sensor, save_settings on one worker, load before start;
// panel_output/alert_output on UI task: bounded, never invoke LVGL.

using RioReadSensor=bool(*)(void*,RioSensorSample*);
using RioWakeRequest=void(*)(void*); // called only by UI task; no LVGL from an ISR/other task
struct RioRtosConfig {
 RioDeviceConfig device;                      // real LVGL port, UI-owned callbacks
 bool enable_gateway;
 RioEspGatewayConfig gateway;                 // securely provisioned; no default credentials
 bool enable_voice;
 RioVoiceConfig voice;                        // PSRAM buffer + authenticated transport + BSP
 RioReadSensor read_sensor;
 RioWakeRequest wake;
 void* sensor_ctx;
 RioClockRead read_clock;
 RioSettingsLoad load_settings;
 RioSettingsSave save_settings;
 RioPanelOutput panel_output;
 RioAlertOutput alert_output;
 void* board_ctx;
 uint32_t idle_timeout_ms; // V2 optional screen blanking, 0 disables
 bool enable_power_policy;RioPowerConfig power;
 void (*power_report)(void*,const RioPowerStats*);
 uint8_t gps_sources;
 bool (*gps_start)(void*);
 RioGpsPoll (*gps_poll)(void*,RioGpsFix*);
 void (*gps_stop)(void*);
 void* gps_ctx;
 RioSettingsLoad load_fitness;
 RioSettingsSave save_fitness;
 const RioLocalTrack* local_tracks=nullptr;
 size_t local_track_count=0;
 const char* mini_public_key=nullptr;
 const uint8_t* mini_package=nullptr;
 size_t mini_package_bytes=0;
 bool (*svg_asset_read)(uint32_t,uint8_t*,size_t,void*)=nullptr; // board-provisioned read-only pack
 void* svg_asset_ctx=nullptr;
 size_t svg_asset_bytes=0;
 bool (*companion_clock_set)(int64_t,int16_t)=nullptr; // target-owned RTC setter
 bool shared_speaker_alert=false; // optional generated tone on worker-owned I2S, no haptic

};
struct RioRtosStats {
 uint32_t ui_ticks,ui_overruns,dropped_inputs,voice_events,sensor_samples;
 uint32_t ui_stack_free_bytes,voice_stack_free_bytes,sensor_stack_free_bytes;
 bool initialized,gateway_started,voice_available,shutting_down,drained;
 bool prefs_storage_available,prefs_storage_error,panel_available,alert_available;
 uint32_t prefs_writes,clock_samples,fitness_writes,gps_fixes;
 bool fitness_storage_available,fitness_storage_error;

};
// Starting once only; UI init result exposed in stats. A false result is fail closed.
bool rio_rtos_start(const RioRtosConfig&);
// Task-context posting. Debounce GPIO/IMU on BSP task first. Not an ISR API.
bool rio_rtos_post(RioInputEvent);
// Board conditioner callback; supports same input semantics and stop latch.
bool rio_rtos_board_emit(void*,RioBoardInput);
// Separate stop request latches release independent of queued input.
void rio_rtos_request_stop();
// Cooperative shutdown: cancels current voice, stops gateway, UI exits without reinit.
// Board waits until separately authorized workers have drained before power-off.
void rio_rtos_shutdown();
RioRtosStats rio_rtos_stats();
