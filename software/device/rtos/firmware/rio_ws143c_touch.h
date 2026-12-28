#pragma once
#include <stdint.h>
#include <stdbool.h>

// CST820 capacitive touch driver for Waveshare ESP32-S3-Touch-AMOLED-1.43C (I2C 0x15).
bool rio_ws143c_touch_init();
bool rio_ws143c_touch_read(int32_t* x, int32_t* y, bool* pressed, void* ctx);
