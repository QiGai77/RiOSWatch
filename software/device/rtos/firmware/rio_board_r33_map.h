#pragma once
#include <stdint.h>

// R33 main + R33 crown, derived from the native schematic netlist.
// Pin constants describe physical wiring only. They never initialize a pin,
// authorize population, or allow the REVIEW-HOLD target to be flashed.
namespace rio_r33 {
constexpr int boot=0, touch_int=1, touch_rst=2;
constexpr int crown_push=4, enc_b=5, mic_bclk=6, mic_ws=7, mic_data=8;
constexpr int lcd_cs=9, lcd_sck=10, lcd_d0=11, lcd_d1=12, lcd_d2=13, lcd_d3=14;
constexpr int spk_bclk=15, spk_ws=16, spk_data=17, imu_int=18;
constexpr int usb_dm=19, usb_dp=20, lcd_rst=21;
constexpr int enc_a=38, plus_key=39, minus_key=40, lcd_oe_n=41, lcd_vci_ctl=42;
constexpr int gnss_rx=44, i2c_sda=47, i2c_scl=48;
constexpr int gnss_uart=2;
constexpr uint32_t gnss_baud=9600;
// 7-bit I2C addresses. Touch controller address intentionally not assigned yet.
constexpr uint8_t io_expander_address=0x49, ppg_address=0x62;
constexpr uint8_t imu_address=0x6a, fuel_address=0x36, haptic_address=0x5a;
constexpr uint8_t amp_expander_pin=0, gnss_expander_pin=1;
constexpr bool buttons_active_low=true;
constexpr bool flashable=false;
// GPIO 35/36/37 belong to octal PSRAM, 3/45/46 strap-related, 43 NC.
// TE and fuel alert are test pads only; they are not GPIO interrupts.
}
