#pragma once
#include "rio_power.h"
#include "rio_board_ws143c_map.h"
// Explicit local request only after RTOS workers/flash/audio/RF have drained.
// Sleep is not a mechanism for bypassing permission or continuing a remote task.
struct RioEspSleepConfig {uint64_t wake_gpio_mask;bool active_low;uint64_t timer_us;bool (*peripherals_quiescent)(void*);bool (*network_disconnected)(void*);bool (*alarm_wake_checked)(void*);void* ctx;
 bool candidate_harness=false;
 bool (*candidate_wake_qualified)(void*)=nullptr;
 bool (*resume_after_light_sleep)(void*)=nullptr;
};
bool rio_esp_sleep(bool physical_confirm,bool deep,const RioEspSleepConfig&);
uint32_t rio_esp_wake_cause();
