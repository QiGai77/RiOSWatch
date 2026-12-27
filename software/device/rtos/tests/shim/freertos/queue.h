#pragma once
#include "FreeRTOS.h"
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <vector>
#include <cstring>
struct StaticQueue_t{size_t length=0,size=0;std::mutex lock;std::condition_variable ready;std::deque<std::vector<uint8_t>> values;};
using QueueHandle_t=StaticQueue_t*;
inline QueueHandle_t xQueueCreateStatic(UBaseType_t l,UBaseType_t sz,uint8_t*,StaticQueue_t* q){q->length=l;q->size=sz;return q;}
inline QueueHandle_t xQueueCreate(UBaseType_t l,UBaseType_t sz){return xQueueCreateStatic(l,sz,nullptr,new StaticQueue_t);}
inline BaseType_t xQueueReset(QueueHandle_t q){std::lock_guard<std::mutex> lock(q->lock);q->values.clear();return pdPASS;}
inline BaseType_t xQueueSend(QueueHandle_t q,const void* p,TickType_t){std::lock_guard<std::mutex> lock(q->lock);if(q->values.size()>=q->length)return pdFAIL;const auto* b=(const uint8_t*)p;q->values.emplace_back(b,b+q->size);q->ready.notify_one();return pdPASS;}
inline BaseType_t xQueueReceive(QueueHandle_t q,void* p,TickType_t wait){std::unique_lock<std::mutex> lock(q->lock);if(wait&&q->values.empty())q->ready.wait_for(lock,std::chrono::milliseconds(wait),[&]{return !q->values.empty();});if(q->values.empty())return pdFAIL;memcpy(p,q->values.front().data(),q->size);q->values.pop_front();return pdPASS;}
inline BaseType_t xQueueOverwrite(QueueHandle_t q,const void* p){std::lock_guard<std::mutex> lock(q->lock);q->values.clear();const auto* b=(const uint8_t*)p;q->values.emplace_back(b,b+q->size);q->ready.notify_one();return pdPASS;}

inline UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q){std::lock_guard<std::mutex> lock(q->lock);return UBaseType_t(q->values.size());}
