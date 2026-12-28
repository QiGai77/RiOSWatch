#include "rio_ws143c_touch.h"
#include "rio_ws143c_bus.h"
#include "rio_board_ws143c_map.h"

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <atomic>

namespace {
bool touch_inited = false;
std::atomic<bool> irq_pending{false};
int32_t cached_x = 0;
int32_t cached_y = 0;
bool cached_pressed = false;

void IRAM_ATTR tp_isr() { irq_pending.store(true, std::memory_order_release); }
} // namespace

bool rio_ws143c_touch_init() {
 if (touch_inited) return true;
 if (!rio_ws143c_bus_ready() && !rio_ws143c_bus_init()) return false;

 pinMode(rio_ws143c::tp_rst, OUTPUT);
 digitalWrite(rio_ws143c::tp_rst, LOW);
 delay(10);
 digitalWrite(rio_ws143c::tp_rst, HIGH);
 delay(50);

 pinMode(rio_ws143c::tp_int, INPUT_PULLUP);
 attachInterrupt(digitalPinToInterrupt(rio_ws143c::tp_int), tp_isr, FALLING);

 // Probe CST820 chip ID (0xA7) best-effort; CST820 may sleep until first touch.
 uint8_t chip_id = 0;
 (void)rio_ws143c_i2c_read_reg(rio_ws143c::touch_address, 0xA7, &chip_id, 1);

 touch_inited = true;
 return true;
}

bool rio_ws143c_touch_read(int32_t* x, int32_t* y, bool* pressed, void*) {
 if (!touch_inited || !x || !y || !pressed) return false;
 const bool had_irq = irq_pending.exchange(false, std::memory_order_acq_rel);
 const bool int_low = digitalRead(rio_ws143c::tp_int) == LOW;
 if (!had_irq && !int_low && !cached_pressed) {
  *x = cached_x;
  *y = cached_y;
  *pressed = false;
  return true;
 }
 uint8_t raw[5]{}; // 0x02: fingers, 0x03: XH, 0x04: XL, 0x05: YH, 0x06: YL
 if (!rio_ws143c_i2c_read_reg(rio_ws143c::touch_address, 0x02, raw, sizeof(raw))) {
  // CST820 sleeps when idle and may NACK polls without an active touch.
  if (!int_low && !had_irq) {
   cached_pressed = false;
   *x = cached_x;
   *y = cached_y;
   *pressed = false;
   return true;
  }
  return false;
 }
 const uint8_t fingers = raw[0] & 0x0F;
 if (fingers == 0) {
  cached_pressed = false;
  *x = cached_x;
  *y = cached_y;
  *pressed = false;
  return true;
 }
 const int32_t px = ((int32_t(raw[1] & 0x0F)) << 8) | raw[2];
 const int32_t py = ((int32_t(raw[3] & 0x0F)) << 8) | raw[4];
 if (px < 0 || py < 0 || px >= rio_ws143c::lcd_width || py >= rio_ws143c::lcd_height) {
  return false;
 }
 cached_x = px;
 cached_y = py;
 cached_pressed = true;
 *x = px;
 *y = py;
 *pressed = true;
 return true;
}
#else
bool rio_ws143c_touch_init() { return false; }
bool rio_ws143c_touch_read(int32_t*, int32_t*, bool*, void*) { return false; }
#endif
