#pragma once
#include "rio_rtos_runtime.h"
// Independent owner-consented fitness history record; invalid record rejected
// without erase/overwrite. NVS namespace is separate from daily preferences.
RioPrefsLoad rio_esp_fitness_load(void*,uint8_t*,size_t);
bool rio_esp_fitness_save(void*,const uint8_t*,size_t);
