#include "rio_ws143c_bus.h"
#include "rio_board_ws143c_map.h"

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
SemaphoreHandle_t bus_mutex = nullptr;
bool bus_inited = false;
constexpr TickType_t LOCK_TICKS = pdMS_TO_TICKS(50);
} // namespace

bool rio_ws143c_bus_init() {
 if (bus_inited) return true;
 if (!bus_mutex) {
  bus_mutex = xSemaphoreCreateMutex();
  if (!bus_mutex) return false;
 }
 if (xSemaphoreTake(bus_mutex, LOCK_TICKS) != pdTRUE) return false;
 Wire.setTimeOut(40);
 const bool ok = Wire.begin(rio_ws143c::i2c_sda, rio_ws143c::i2c_scl, 400000);
 bus_inited = ok;
 xSemaphoreGive(bus_mutex);
 return ok;
}

bool rio_ws143c_bus_ready() { return bus_inited && bus_mutex != nullptr; }

bool rio_ws143c_i2c_write(uint8_t addr, const uint8_t* data, size_t len) {
 if (!bus_inited || !bus_mutex || !data || !len) return false;
 if (xSemaphoreTake(bus_mutex, LOCK_TICKS) != pdTRUE) return false;
 Wire.beginTransmission(addr);
 const size_t written = Wire.write(data, len);
 const uint8_t err = (written == len) ? Wire.endTransmission(true) : 4;
 xSemaphoreGive(bus_mutex);
 return err == 0;
}

bool rio_ws143c_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val) {
 const uint8_t buf[2] = {reg, val};
 return rio_ws143c_i2c_write(addr, buf, 2);
}

bool rio_ws143c_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t* out, size_t len) {
 if (!bus_inited || !bus_mutex || !out || !len) return false;
 if (xSemaphoreTake(bus_mutex, LOCK_TICKS) != pdTRUE) return false;
 Wire.beginTransmission(addr);
 const size_t written = Wire.write(reg);
 const uint8_t err = (written == 1) ? Wire.endTransmission(false) : 4;
 size_t got = 0;
 if (err == 0) {
  got = Wire.requestFrom(static_cast<int>(addr), static_cast<int>(len), 1);
  for (size_t i = 0; i < got && i < len; ++i) {
   const int v = Wire.read();
   if (v < 0) { got = i; break; }
   out[i] = static_cast<uint8_t>(v);
  }
 }
 while (Wire.available()) (void)Wire.read();
 xSemaphoreGive(bus_mutex);
 return err == 0 && got == len;
}
#else
bool rio_ws143c_bus_init() { return false; }
bool rio_ws143c_bus_ready() { return false; }
bool rio_ws143c_i2c_write(uint8_t, const uint8_t*, size_t) { return false; }
bool rio_ws143c_i2c_write_reg(uint8_t, uint8_t, uint8_t) { return false; }
bool rio_ws143c_i2c_read_reg(uint8_t, uint8_t, uint8_t*, size_t) { return false; }
#endif
