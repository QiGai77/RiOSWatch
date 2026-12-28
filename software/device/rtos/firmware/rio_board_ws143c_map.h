#pragma once
#include <stdint.h>
#include <stddef.h>

// Verified pinout & peripheral contract for Waveshare ESP32-S3-Touch-AMOLED-1.43C
// Source: Waveshare official ESP32-S3-Touch-AMOLED-1.43C-Schematic.pdf
namespace rio_ws143c {
// Physical GPIO assignments (ESP32-S3-PICO-1-N8R8, 8 MiB Flash / 8 MiB OPI PSRAM)
constexpr int boot_btn = 0;
constexpr int bat_adc  = 4;
constexpr int chg_led  = 5;
constexpr int chg_stat = 7;

constexpr int lcd_te   = 8;
constexpr int lcd_d0   = 9;
constexpr int lcd_d1   = 10;
constexpr int lcd_d2   = 11;
constexpr int lcd_d3   = 12;
constexpr int lcd_rst  = 13;
constexpr int lcd_clk  = 14;
constexpr int lcd_cs   = 15;

constexpr int tp_rst   = 16;
constexpr int tp_int   = 17;

constexpr int codec_en = 18;
constexpr int usb_dm   = 19;
constexpr int usb_dp   = 20;

// Note: GPIO 33..37 are internally used by OPI PSRAM on ESP32-S3-PICO-1-N8R8.
constexpr int i2s_mclk = 38;
constexpr int i2s_sclk = 39;
constexpr int i2s_lrck = 40;
constexpr int i2s_dout = 41; // ESP32 -> ES8311 DSDIN
constexpr int i2s_din  = 42; // ES7210 SDOUT1 -> ESP32
constexpr int pa_ctrl  = 46; // NS4150B CTRL (active-high, 10k pulldown)

constexpr int i2c_sda  = 47;
constexpr int i2c_scl  = 48;

// 7-bit I2C addresses
constexpr uint8_t touch_address     = 0x15; // CST820
constexpr uint8_t codec_dac_address = 0x18; // ES8311
constexpr uint8_t codec_adc_address = 0x40; // ES7210 (AD0=0, AD1=0)

// Display geometry
constexpr uint16_t lcd_width      = 466;
constexpr uint16_t lcd_height     = 466;
constexpr uint16_t lcd_col_offset = 8; // Waveshare CO5300 MADCTL=0xC0 gap=0x08

// Battery voltage divider: R5=200k, R7=200k => Vbat = 2 * Vadc
constexpr uint32_t bat_adc_divider_num = 2;
constexpr uint32_t bat_adc_divider_den = 1;

constexpr bool buttons_active_low = true;
constexpr uint32_t flash_bytes    = 8u * 1024u * 1024u;
constexpr bool flashable          = true;
} // namespace rio_ws143c

namespace rio_ws143c_wake {
constexpr int boot_btn = rio_ws143c::boot_btn;
constexpr int tp_int   = rio_ws143c::tp_int;
constexpr uint64_t pin(int n) { return UINT64_C(1) << n; }
constexpr uint64_t deep_keys  = pin(boot_btn) | pin(tp_int);
constexpr uint64_t light_keys = pin(boot_btn) | pin(tp_int);
constexpr bool key_mask_allowed(bool deep, bool active_low, uint64_t mask) {
 return active_low && mask != 0 && (mask & ~(deep ? deep_keys : light_keys)) == 0;
}
} // namespace rio_ws143c_wake
