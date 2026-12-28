#pragma once
#include <stdint.h>
#include <stdbool.h>

// CO5300 466x466 QSPI AMOLED driver for Waveshare ESP32-S3-Touch-AMOLED-1.43C.
bool rio_ws143c_display_init();
bool rio_ws143c_display_flush(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                              const uint8_t* pixels, uint32_t stride_bytes, void* ctx);
bool rio_ws143c_display_wait(void* ctx);
bool rio_ws143c_panel_output(void* ctx, bool awake, uint8_t brightness_pct);
