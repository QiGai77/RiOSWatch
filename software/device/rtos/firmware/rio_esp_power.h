#pragma once
#include "rio_power.h"
#include "rio_board_wake_candidate.h"
// Explicit local request only after RTOS workers/flash/audio/RF have drained.
// RTC pin choice needs reviewed board; no default wiring. Sleep is not a
// mechanism for bypassing permission or continuing a remote task.
struct RioEspSleepConfig {uint64_t wake_gpio_mask;bool active_low;uint64_t timer_us;bool (*peripherals_quiescent)(void*);bool (*network_disconnected)(void*);bool (*alarm_wake_checked)(void*);void* ctx;
 // Opt-in only after the candidate paired harness, input levels and complete
 // wake/restart path are qualified on the exact board. Defaults to off.
 bool candidate_harness=false;
 bool (*candidate_wake_qualified)(void*)=nullptr;
 bool (*resume_after_light_sleep)(void*)=nullptr;
};
bool rio_esp_sleep(bool physical_confirm,bool deep,const RioEspSleepConfig&);
uint32_t rio_esp_wake_cause();
