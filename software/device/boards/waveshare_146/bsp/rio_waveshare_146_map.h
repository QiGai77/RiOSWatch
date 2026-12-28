#pragma once
// Waveshare official pin table, read-only hardware contract.
namespace rio_ws146 {
constexpr int physical=412, logical=466;
constexpr int lcd_d0=46;
constexpr int lcd_d1=45;
constexpr int lcd_d2=42;
constexpr int lcd_d3=41;
constexpr int lcd_sck=40;
constexpr int lcd_cs=21;
constexpr int lcd_te=18;
constexpr int backlight=5;
constexpr int i2c_sda=11;
constexpr int i2c_scl=10;
constexpr int touch_int=4;
constexpr int boot=0;
constexpr int power_key=6;
constexpr int power_hold=7;
constexpr int battery_adc=8;
constexpr int mic_bclk=15;
constexpr int mic_ws=2;
constexpr int mic_data=39;
constexpr int spk_bclk=48;
constexpr int spk_ws=38;
constexpr int spk_data=47;
constexpr int sd_miso=16;
constexpr int sd_mosi=17;
constexpr int sd_sck=14;
constexpr int rtc_int=9;

constexpr int expander=0x20, touch=0x53, imu=0x6b, rtc=0x51;
constexpr int touch_reset_bit=0, lcd_reset_bit=1, sd_cs_bit=2;
}
