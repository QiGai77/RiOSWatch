#pragma once
#include "rio_voice.h"
/* Arduino ESP32-S3 network transport only; does not join WiFi, configure RTC,
 * access mic/speaker, or create a worker task. Caller explicitly owns these. */
struct RioVoiceEspConfig {const char* https_origin;const char* ca_pem;const char* bearer_token;};
struct RioVoiceEsp;
RioVoiceEsp* rio_voice_esp_create(const RioVoiceEspConfig&);
void rio_voice_esp_destroy(RioVoiceEsp*); // after voice worker stopped
bool rio_voice_esp_ready(void*);
bool rio_voice_esp_http(void*,const RioVoiceHttpRequest*,RioVoiceHttpResponse*,RioVoiceCancelCheck,void*);
bool rio_voice_esp_sha256(const uint8_t*,size_t,uint8_t out[32]);
/* Optional explicit PSRAM-only allocation; never fallback to internal RAM.
 * Caller wipes/frees after idle; no implicit allocation at WiFi startup. */
bool rio_voice_esp_allocate(bool with_sound,uint8_t** audio,size_t* audio_size,uint8_t** work,size_t* work_size);
void rio_voice_esp_free(uint8_t*,size_t,uint8_t*,size_t);
