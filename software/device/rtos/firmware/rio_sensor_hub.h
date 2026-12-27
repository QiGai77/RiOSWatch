#pragma once
#include "rio_daily.h"
#include <stdint.h>
// Board-owned actual readings with fresh timestamps and explicit quality gates.
struct RioAcquiredSensors {RioLocalSensors measured;uint32_t captured_ms;uint8_t quality_pct;};
using RioSensorAcquire=bool(*)(void*,RioAcquiredSensors*);
struct RioSensorHubConfig {void* ctx;RioSensorAcquire battery_imu;RioSensorAcquire ppg;RioSensorAcquire pedometer;RioSensorAcquire mic_level;uint8_t ppg_min_quality_pct=80;
 // Optional stateful acquisition: receives permission even on revoke to stop light.
 bool (*ppg_session)(void*,uint32_t,bool,RioAcquiredSensors*)=nullptr;
 void* ppg_session_ctx=nullptr;};
bool rio_sensor_hub_read(const RioSensorHubConfig&,uint32_t now_ms,bool ppg_permission,RioLocalSensors&);
