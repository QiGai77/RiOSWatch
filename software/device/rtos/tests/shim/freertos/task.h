#pragma once
#include "FreeRTOS.h"
#include <thread>
#include <chrono>
#include <mutex>
#include <vector>
#include <algorithm>
#include <atomic>
using TaskHandle_t=std::thread*;
inline std::vector<std::thread*> shim_tasks;
inline std::mutex shim_lock;
inline auto shim_start=std::chrono::steady_clock::now();
inline std::atomic<uint32_t> shim_tick_offset{0};
inline TickType_t xTaskGetTickCount(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-shim_start).count()+shim_tick_offset.load();}
inline void vTaskDelay(TickType_t n){std::this_thread::sleep_for(std::chrono::milliseconds(n));}
inline void vTaskDelayUntil(TickType_t* last,TickType_t period){*last+=period;auto now=xTaskGetTickCount();if(*last>now)vTaskDelay(*last-now);}
inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t){return 1024;}
inline void vTaskDelete(TaskHandle_t){}
inline BaseType_t xTaskCreatePinnedToCore(void(*f)(void*),const char*,uint32_t,void* arg,UBaseType_t,TaskHandle_t* out,BaseType_t){
 auto* t=new std::thread([=]{f(arg);});{std::lock_guard<std::mutex> g(shim_lock);shim_tasks.push_back(t);}if(out)*out=t;return pdPASS;
}
inline void shim_join(){for(auto* t:shim_tasks){t->join();delete t;}shim_tasks.clear();}
