#pragma once
#include "rio_rtos_runtime.h"
#include <stdint.h>
#include <stddef.h>

// ESP32-S3 implementation of GPIO polling, NVS, system RTC and I2S audio.
struct RioEspInputPins {int crown,plus,minus,encoder_a,encoder_b;bool buttons_active_low;};
struct RioEspInputs {RioEspInputPins pins;RioBoardConditioner conditioner;bool initialized;};
bool rio_esp_inputs_init(RioEspInputs*,const RioEspInputPins&,const RioBoardInputConfig&);
// Poll switches every 3–10ms. Pass motion pointer only for fresh sample,
// null on other polls; pass sample with no ACCEL flag on acquisition error.
void rio_esp_inputs_poll(RioEspInputs*,uint32_t now_ms,const RioLocalSensors* actual_motion);
void rio_esp_inputs_end(RioEspInputs*);

RioPrefsLoad rio_esp_prefs_load(void*,uint8_t*,size_t);
bool rio_esp_prefs_save(void*,const uint8_t*,size_t);
struct RioEspClockConfig {int16_t utc_offset_minutes;bool (*trusted_time)(void*);void* ctx;};
bool rio_esp_clock_read(void* ctx,RioUtcSample* out);

struct RioEspI2sConfig {
 int mic_bclk,mic_ws,mic_data;
 int spk_bclk,spk_ws,spk_data;
 bool mic_right;uint8_t mic_shift; // measured mic word alignment, e.g. board-specific signed shift
 void (*amp_enable)(void*,bool);void* amp_ctx;
 bool (*amp_enable_checked)(void*,bool)=nullptr;
};
struct RioEspI2s;
RioEspI2s* rio_esp_i2s_create(const RioEspI2sConfig&);
void rio_esp_i2s_destroy(RioEspI2s*); // only after workers drained
// Returns true only after a checked control callback confirmed disable.
bool rio_esp_i2s_amp_off_confirmed(RioEspI2s*);
void rio_esp_i2s_volume(uint8_t,bool,void*);
RioVoiceBsp rio_esp_i2s_callbacks(RioEspI2s*); // worker-owned I2S capture/playback
