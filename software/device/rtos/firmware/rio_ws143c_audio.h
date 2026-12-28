#pragma once
#include "rio_voice.h"
#include <stdint.h>
#include <stdbool.h>

// Audio BSP for Waveshare ESP32-S3-Touch-AMOLED-1.43C:
// ES8311 DAC (0x18) + ES7210 Dual-Mic ADC (0x40) + NS4150B PA (GPIO46) + CODEC_EN (GPIO18).
bool rio_ws143c_audio_init();
void rio_ws143c_audio_volume(uint8_t level, bool mute, void* ctx);
RioVoiceBsp rio_ws143c_audio_callbacks();
