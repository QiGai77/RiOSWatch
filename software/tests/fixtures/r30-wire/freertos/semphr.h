#pragma once
#include "FreeRTOS.h"
#include <mutex>
#include <chrono>
struct FakeSemaphore {std::timed_mutex m;};
using SemaphoreHandle_t=FakeSemaphore*;
inline int xSemaphoreTake(SemaphoreHandle_t h,TickType_t n){return h->m.try_lock_for(std::chrono::milliseconds(n))?pdTRUE:pdFALSE;}
inline int xSemaphoreGive(SemaphoreHandle_t h){h->m.unlock();return pdTRUE;}
