#pragma once
#include "rio_r30_power.h"
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ESP32 Arduino 3.3.11 adapter. The owner must initialize the shared
// master bus and set a finite Wire timeout, and all other bus clients
// must use the SAME non-recursive FreeRTOS mutex for complete transfers.
// The context does not create, own, configure or reset Wire or the mutex.
struct RioR30WireContext {
 TwoWire* wire=nullptr;
 SemaphoreHandle_t bus_mutex=nullptr;
 TickType_t lock_wait_ticks=0;
 uint16_t max_transaction_ms=0;
 bool bus_initialized=false;
 RioR30I2c backend(){return {this,transfer};}
 static bool transfer(void*,uint8_t,const uint8_t*,size_t,uint8_t*,size_t);
};
