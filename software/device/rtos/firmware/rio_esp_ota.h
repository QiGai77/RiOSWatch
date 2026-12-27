#pragma once
#include "rio_ota.h"
// Locally pinned release origin, CA, manufacturer key, and reviewed exact PCB ID.
// Invoke only from explicit local OTA update worker. Never auto reboot.
struct RioEspOtaConfig {const char* https_origin;const char* ca_pem;const char* manufacturer_pubkey_pem;const char* board;
 uint32_t installed_build;bool (*trusted_clock)(void*);bool (*battery)(void*,uint8_t*);
 bool (*service_quiescent)(void*);bool (*cancelled)(void*);void (*progress)(void*,uint32_t,uint32_t);void* ctx;};
RioOtaResult rio_esp_ota_install(const RioEspOtaConfig&,bool physical_confirm,const uint8_t*,size_t,const uint8_t*,size_t);
struct RioOtaSelfTest {bool display_ok,touch_or_keys_ok,storage_ok,rtc_ok,network_ok,ui_worker_ok;};
RioOtaResult rio_esp_ota_boot_health(bool physical_confirm,const RioOtaSelfTest&);
RioOtaResult rio_esp_ota_rollback(bool physical_confirm);
bool rio_esp_ota_pending_verify();
