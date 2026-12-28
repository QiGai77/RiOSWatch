#pragma once
#include "rio_rtos_runtime.h"
#include <stdint.h>
#include <stddef.h>
#include "rio_board_r33_map.h"

// ESP32-S3 implementation of GPIO polling, NVS, system RTC and I2S audio.
// Pin numbers are supplied ONLY after actual board review. No default mapping.
struct RioEspInputPins {int crown,plus,minus,encoder_a,encoder_b;bool buttons_active_low;};
struct RioEspInputs {RioEspInputPins pins;RioBoardConditioner conditioner;bool initialized;};
// Value-only configuration for the R33 paired harness; not authorization to init.
constexpr RioEspInputPins rio_r33_input_pins(){return {rio_r33::crown_push,rio_r33::plus_key,rio_r33::minus_key,rio_r33::enc_a,rio_r33::enc_b,rio_r33::buttons_active_low};}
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
 // R30 must use the checked callback, never the legacy void callback.
 bool (*amp_enable_checked)(void*,bool)=nullptr;
 bool fixed_amp_no_gpio=false; // PCM5101 board; no hardware-off claim
};
// Call only with measured word shift and checked, physically qualified amp control.
constexpr RioEspI2sConfig rio_r33_audio_pins(uint8_t measured_shift,bool (*checked_amp)(void*,bool),void* ctx){return {rio_r33::mic_bclk,rio_r33::mic_ws,rio_r33::mic_data,rio_r33::spk_bclk,rio_r33::spk_ws,rio_r33::spk_data,false,measured_shift,nullptr,ctx,checked_amp};}
struct RioEspI2s;
RioEspI2s* rio_esp_i2s_create(const RioEspI2sConfig&);
void rio_esp_i2s_destroy(RioEspI2s*); // only after workers drained
// Returns true only after a checked control callback confirmed disable.
bool rio_esp_i2s_amp_off_confirmed(RioEspI2s*);
void rio_esp_i2s_volume(uint8_t,bool,void*);
RioVoiceBsp rio_esp_i2s_callbacks(RioEspI2s*); // worker-owned I2S capture/playback
