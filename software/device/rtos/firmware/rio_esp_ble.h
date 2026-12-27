#pragma once
#include <stdbool.h>
#include <stdint.h>
// Owner-visible initial Wi-Fi provisioning only. Never enables remote-control
// privileges, accepts gateway tokens/certificates, or pairs a desktop/phone.
// Must call from the one local setup task after a physical confirmation gesture.
// No BLE provisioning runs alongside the gateway. Existing credentials are
// preserved, re-provisioning/erase is intentionally a separate explicit step.
enum class RioBleState:uint8_t { Idle, Active, Stopping, Connected, Expired, Failed, AlreadyConfigured };
using RioBleDisplay=void(*)(void*,const char* service_name,const char* one_time_pop); // clear with nullptr on stop
bool rio_esp_ble_begin(bool physical_confirm,RioBleDisplay,void* ctx);
RioBleState rio_esp_ble_poll();
void rio_esp_ble_cancel(); // stop, no future automatic reconnect
// Copy STA credentials into caller-owned buffers ONLY after authorized setup,
// for explicit use by existing Gateway config. Zero on failure; caller wipes.
bool rio_esp_ble_take_wifi(char (&ssid)[33],char (&password)[65]);
