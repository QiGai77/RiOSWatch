# RiOS Watch 硬件 · Waveshare ESP32-S3-Touch-AMOLED-1.43C

RiOS Watch 当前以 **微雪（Waveshare）ESP32-S3-Touch-AMOLED-1.43C** 成品圆屏开发板作为唯一标准硬件目标。原自研 R33 四板方案已从本仓库移除，固件与分区表直接面向该开发板可烧录运行。

- 官方 Wiki：[Waveshare ESP32-S3-Touch-AMOLED-1.43C](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43C)
- 官方原理图：[ESP32-S3-Touch-AMOLED-1.43C-Schematic.pdf](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.43C/blob/main/hardware/schematic/ESP32-S3-Touch-AMOLED-1.43C-Schematic.pdf)
- 固件板级合同：[software/device/boards/waveshare_amoled_143c/README.md](../software/device/boards/waveshare_amoled_143c/README.md)

## 核心规格（依据官方原理图核对）

| 模块 | 型号 / 规格 | 备注 |
|---|---|---|
| 主控 | `ESP32-S3-PICO-1-N8R8` | **8 MiB QIO Flash** · **8 MiB OPI PSRAM**（GPIO33–37 为内部 OPI PSRAM 占用） |
| 屏幕 | 1.43 英寸圆形 AMOLED · **CO5300** · 466 × 466 | QSPI 接口，硬件 TE 同步（GPIO8），`VCI_EN` 由 10kΩ 上拉至 3.3V |
| 触摸 | **CST820**（I²C `0x15`） | 共享 I²C 总线（GPIO47/48，4.7kΩ 上拉），独立 RST/INT |
| 音频编解码 | **ES8311** DAC（`0x18`）+ **ES7210** 双麦 ADC（`0x40`） | 硬件 AEC 回声消除回路，`RT9193-33PB` A3V3 LDO 使能（GPIO18） |
| 功放 | **NS4150B**（BTL 单声道） | 使能脚 `PA_CTRL`（GPIO46，10kΩ 下拉） |
| 电源 / 充电 | **ETA6098** + **TPS63020DSJR** + **ECJ23001** | `BAT_ADC` 1:1 200kΩ/200kΩ 分压（GPIO4），充电状态 `CHG_STAT`（GPIO7），状态灯 `CHG_LED`（GPIO5） |
| 按键 | `K1`（`BOOT` / GPIO0）+ `K2`（`PWR` 硬件锁存） | GPIO0 承担短按确认 / 长按语音 PTT / 双击停止与唤醒 |
| USB | 原生 USB-CDC（GPIO19 / GPIO20） | 烧录、串口日志与供电 |

## 完整引脚分配

| 功能 | 信号 | GPIO | 说明 |
|---|---|---:|---|
| 屏幕 QSPI | `LCD_TE` | 8 | V-Blank 帧同步信号 |
| 屏幕 QSPI | `LCD_D0` / `D1` / `D2` / `D3` | 9 / 10 / 11 / 12 | 四线 QSPI 数据 |
| 屏幕 QSPI | `LCD_RST` / `LCD_CLK` / `LCD_CS` | 13 / 14 / 15 | 40 MHz QSPI 控制线（466×466 列偏移 `col_offset = 6`） |
| 触摸 | `TP_RST` / `TP_INT` | 16 / 17 | CST820 复位与低电平中断（`GPIO17` 支持 RTC 唤醒） |
| 共享 I²C | `I2C_SDA` / `I2C_SCL` | 47 / 48 | CST820 (`0x15`) · ES8311 (`0x18`) · ES7210 (`0x40`)，400 kHz |
| 音频电源 | `CODEC_EN` / `PA_CTRL` | 18 / 46 | A3V3 LDO 使能 / NS4150B 功放使能（高有效） |
| 音频 I²S | `MCLK` / `SCLK` / `LRCK` | 38 / 39 / 40 | `I2S_NUM_0` 全双工主时钟（256×fs） |
| 音频 I²S | `DOUT` / `DIN` | 41 / 42 | DOUT → ES8311 DSDIN；DIN ← ES7210 SDOUT1 |
| 电源监控 | `BAT_ADC` / `CHG_LED` / `CHG_STAT` | 4 / 5 / 7 | 电池分压采样 / 绿灯（低亮）/ 充电中（低有效） |
| 按键 | `BOOT_BTN` | 0 | 10kΩ 上拉 + 100nF 消抖（支持深睡唤醒） |
| USB | `USB_DM` / `USB_DP` | 19 / 20 | ESP32-S3 原生硬件 CDC |

## 明确缺失的外设（软件显式降级，不伪造数据）

Waveshare 1.43C **不包含** 旋转编码器（表冠）、独立 `+`/`-` 键、IMU（加速度计/陀螺仪）、心率 PPG、GNSS、线性马达和外部独立 RTC 芯片。对应界面与传感器服务在固件中保持 `unavailable`，时间同步通过 Wi-Fi SNTP + ESP32-S3 内部 RTC 完成。

## 8 MiB Flash 分区布局

详见 [software/device/rtos/waveshare_143c/partitions.csv](../software/device/rtos/waveshare_143c/partitions.csv)：

- `nvs` (`0x9000`, 20 KiB) · `otadata` (`0xe000`, 8 KiB)
- `app0` (`0x10000`, 3.5 MiB) · `app1` (`0x390000`, 3.5 MiB)
- `fitness` (`0x710000`, 64 KiB) · `storage` (`0x720000`, 832 KiB) · `coredump` (`0x7f0000`, 64 KiB)

## Blender 4.5 手表外壳与 3D 打印件

依据官方机械图纸 [`ESP32-S3-Touch-AMOLED-1.43C-Drawing-20260309.pdf`](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.43C/blob/main/hardware/mechanical/ESP32-S3-Touch-AMOLED-1.43C-Drawing-20260309.pdf)（整机外径 Ø50.20 mm、玻璃 Ø48.00 mm、显示有效区 Ø36.55 mm、厚 14.5 mm），在 [`hardware/enclosure/`](enclosure) 下提供零焊接卡扣式适配表壳：

- 可复现建模脚本：[build_enclosure.py](enclosure/build_enclosure.py)
- Blender 工程文件：[rios-ws143c-watch-case.blend](enclosure/rios-ws143c-watch-case.blend)
- 3D 打印 STL（毫米单位，54.60 × 71.00 × 15.80 mm，适配 22 mm 快拆表带）：[rios-ws143c-watch-cradle.stl](enclosure/rios-ws143c-watch-cradle.stl)

| 整机 3/4 视角 | 侧面接口视角（USB-C / 声孔） | 爆炸装配视角 |
|---|---|---|
| ![Hero](enclosure/render-hero.png) | ![Side](enclosure/render-side-profile.png) | ![Exploded](enclosure/render-exploded.png) |

