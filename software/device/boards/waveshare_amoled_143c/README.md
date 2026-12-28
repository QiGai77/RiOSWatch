# Waveshare ESP32-S3-Touch-AMOLED-1.43C Board Contract

本目录定义 **Waveshare ESP32-S3-Touch-AMOLED-1.43C** 开发板的引脚合同与构建元数据，与 [`rio_board_ws143c_map.h`](../../rtos/firmware/rio_board_ws143c_map.h) 通过 `target_manifest.py check-board` 自动交叉校验。

- **主控**：`ESP32-S3-PICO-1-N8R8`（8 MiB QIO Flash / 8 MiB OPI PSRAM）
- **屏幕**：CO5300 466×466 圆形 AMOLED（QSPI 40 MHz + GPIO8 TE 同步，`col_offset = 6`）
- **触摸**：CST820（I²C `0x15`，GPIO47/48，RST=16，INT=17）
- **音频**：ES8311 DAC（`0x18`）+ ES7210 双麦 ADC（`0x40` 含硬件 AEC 回路）+ NS4150B 功放（`PA_CTRL=46`，`CODEC_EN=18`）
- **电源与按键**：`BAT_ADC=4`（1:1 分压）、`CHG_STAT=7`、`CHG_LED=5`、`BOOT_BTN=0`（短按确认 / 长按 PTT / 双击停止）
- **缺失外设**：无旋转编码器、无 IMU、无 PPG、无 GNSS、无振动马达、无独立外部 RTC 芯片；固件显式声明不可用，时间由 Wi-Fi SNTP + ESP32 内部 RTC 维护。
