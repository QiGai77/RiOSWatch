#include "rio_ws143c_power.h"
#include "rio_board_ws143c_map.h"

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <algorithm>
#endif

void rio_ws143c_button_init(RioWs143cButton* b, uint32_t debounce_ms,
                            uint32_t hold_ms, uint32_t double_click_ms) {
 if (!b) return;
 *b = RioWs143cButton{};
 b->debounce_ms = debounce_ms;
 b->hold_ms = hold_ms;
 b->double_click_ms = double_click_ms;
}

void rio_ws143c_button_poll(RioWs143cButton* b, bool pressed_now, uint32_t now_ms,
                            RioWs143cEmit emit, void* ctx) {
 if (!b || !emit) return;
 if (!b->initialized) {
  b->initialized = true;
  b->raw = b->stable = pressed_now;
  b->changed_ms = now_ms;
  b->block_until_release = pressed_now;
  return;
 }

 if (pressed_now != b->raw) {
  b->raw = pressed_now;
  b->changed_ms = now_ms;
 }

 if (b->raw != b->stable && now_ms - b->changed_ms >= b->debounce_ms) {
  b->stable = b->raw;
  if (b->stable) {
   b->press_ms = now_ms;
   b->held = false;
   b->block_until_release = false;
   emit(ctx, {RioInputKind::Wake, 0});
  } else {
   if (b->ptt_active) {
    emit(ctx, {RioInputKind::Ptt, 0});
    b->ptt_active = false;
    b->pending_click = false;
   } else if (!b->held && !b->block_until_release) {
    if (b->pending_click && now_ms - b->first_release_ms <= b->double_click_ms) {
     b->pending_click = false;
     emit(ctx, {RioInputKind::Minus, 0});
    } else {
     b->pending_click = true;
     b->first_release_ms = now_ms;
    }
   }
   b->held = false;
   b->block_until_release = false;
  }
 }

 if (b->stable && !b->held && !b->block_until_release &&
     now_ms - b->press_ms >= b->hold_ms) {
  b->held = true;
  b->pending_click = false;
  b->ptt_active = emit(ctx, {RioInputKind::Ptt, 1});
 }

 if (!b->stable && b->pending_click &&
     now_ms - b->first_release_ms > b->double_click_ms) {
  b->pending_click = false;
  emit(ctx, {RioInputKind::CrownClick, 0});
 }
}

#ifdef ARDUINO_ARCH_ESP32
namespace {
uint8_t lipo_soc_from_mv(uint16_t mv) {
 struct Pt { uint16_t mv; uint8_t pct; };
 static constexpr Pt kTable[] = {
  {4200, 100}, {4120, 92}, {4040, 84}, {3960, 74},
  {3880, 62},  {3810, 48}, {3750, 34}, {3690, 20},
  {3580, 10},  {3450, 4},  {3300, 0},
 };
 if (mv >= kTable[0].mv) return 100;
 constexpr size_t N = sizeof(kTable) / sizeof(kTable[0]);
 if (mv <= kTable[N - 1].mv) return 0;
 for (size_t i = 0; i + 1 < N; ++i) {
  if (mv >= kTable[i + 1].mv) {
   const uint32_t span_mv = kTable[i].mv - kTable[i + 1].mv;
   const uint32_t span_pct = kTable[i].pct - kTable[i + 1].pct;
   const uint32_t delta = mv - kTable[i + 1].mv;
   return static_cast<uint8_t>(kTable[i + 1].pct + (delta * span_pct) / span_mv);
  }
 }
 return 0;
}

bool sntp_started = false;
} // namespace

bool rio_ws143c_power_init() {
 pinMode(rio_ws143c::boot_btn, INPUT_PULLUP);
 pinMode(rio_ws143c::chg_stat, INPUT_PULLUP);
 pinMode(rio_ws143c::chg_led, OUTPUT);
 digitalWrite(rio_ws143c::chg_led, HIGH); // active-low LED off initially
 analogReadResolution(12);
 analogSetPinAttenuation(rio_ws143c::bat_adc, ADC_11db);
 return true;
}

bool rio_ws143c_button_hw_pressed() {
 return digitalRead(rio_ws143c::boot_btn) == LOW;
}

bool rio_ws143c_read_sensor(void*, RioSensorSample* out) {
 if (!out) return false;
 *out = RioSensorSample{};
 uint32_t sum_mv = 0;
 for (int i = 0; i < 4; ++i) sum_mv += analogReadMilliVolts(rio_ws143c::bat_adc);
 const uint16_t bat_mv = static_cast<uint16_t>(
     ((sum_mv / 4u) * rio_ws143c::bat_adc_divider_num) / rio_ws143c::bat_adc_divider_den);
 const bool charging = digitalRead(rio_ws143c::chg_stat) == LOW;
 digitalWrite(rio_ws143c::chg_led, charging ? LOW : HIGH);

 if (bat_mv >= 2500 && bat_mv <= 4500) {
  out->battery_valid = true;
  out->battery = lipo_soc_from_mv(bat_mv);
  out->power_valid = true;
  out->battery_mv = bat_mv;
  out->discharge_ma = 0;
 }
 // Absent peripherals (IMU/PPG) remain unmarked in out->local.valid
 return true;
}

void rio_ws143c_sntp_sync(int16_t utc_offset_minutes) {
 if (sntp_started || WiFi.status() != WL_CONNECTED) return;
 sntp_started = true;
 configTime(static_cast<long>(utc_offset_minutes) * 60L, 0,
            "ntp.aliyun.com", "pool.ntp.org", "time.cloudflare.com");
}

bool rio_ws143c_clock_read(void* ctx, RioUtcSample* out) {
 if (!out) return false;
 const int16_t offset = ctx ? *static_cast<const int16_t*>(ctx) : 480;
 if (WiFi.status() == WL_CONNECTED && time(nullptr) < 1704067200LL) {
  rio_ws143c_sntp_sync(offset);
 }
 const time_t t = time(nullptr);
 if (t < 1704067200LL || t > 4102444799LL) return false;
 *out = {static_cast<int64_t>(t), offset};
 return true;
}
#else
bool rio_ws143c_power_init() { return false; }
bool rio_ws143c_read_sensor(void*, RioSensorSample*) { return false; }
void rio_ws143c_sntp_sync(int16_t) {}
bool rio_ws143c_clock_read(void*, RioUtcSample*) { return false; }
bool rio_ws143c_button_hw_pressed() { return false; }
#endif
