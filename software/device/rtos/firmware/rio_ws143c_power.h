#pragma once
#include "rio_rtos_runtime.h"
#include <stdint.h>
#include <stdbool.h>

// Single-button (BOOT GPIO0) conditioner for Waveshare 1.43C:
// - Short click       -> CrownClick (confirm / wake)
// - Hold >= 450 ms    -> Ptt(1) on hold start, Ptt(0) on release
// - Double-click <= 320 ms -> Minus (stop / back)
struct RioWs143cButton {
 bool initialized = false;
 bool raw = false;
 bool stable = false;
 bool held = false;
 bool ptt_active = false;
 bool pending_click = false;
 bool block_until_release = false;
 uint32_t changed_ms = 0;
 uint32_t press_ms = 0;
 uint32_t first_release_ms = 0;
 uint32_t debounce_ms = 20;
 uint32_t hold_ms = 450;
 uint32_t double_click_ms = 320;
};

using RioWs143cEmit = bool (*)(void* ctx, RioInputEvent event);

void rio_ws143c_button_init(RioWs143cButton* b, uint32_t debounce_ms = 20,
                            uint32_t hold_ms = 450, uint32_t double_click_ms = 320);
void rio_ws143c_button_poll(RioWs143cButton* b, bool pressed_now, uint32_t now_ms,
                            RioWs143cEmit emit, void* ctx);

// Hardware power/battery/LED/SNTP helpers for Waveshare 1.43C
bool rio_ws143c_power_init();
bool rio_ws143c_read_sensor(void* ctx, RioSensorSample* out);
void rio_ws143c_sntp_sync(int16_t utc_offset_minutes);
bool rio_ws143c_clock_read(void* ctx, RioUtcSample* out);
bool rio_ws143c_button_hw_pressed();
