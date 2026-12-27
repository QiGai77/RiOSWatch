# RiOS R33 board contract · REVIEW-HOLD

Main R33 (Ø46 mm, four layers), PPG R29, crown R33 and thin GNSS candidate now share one board identity. The directory `rios_r31` and native KiCad stems remain stable compatibility names, not actual revision numbers. The [profile](profile.json) records native board, BOM and review-only manufacture file fingerprints plus the physical GPIO/connector map. [`rio_board_r33_map.h`](../../rtos/firmware/rio_board_r33_map.h) supplies the matching compile-time constants; it never initializes hardware. `python3 software/device/rtos/scripts/target_manifest.py check-board software` checks both artifact content **and actual U1/J2/J3/J5/J6/J7/J8/J9/U13 pads against firmware**.

## Feature and pin map

The mappings below were extracted from the combined native R33 schematic XML, verified on the actual PCB pads, and cross-checked against the [ESP32-S3-WROOM-1U pin table](https://documentation.espressif.com/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf). All pins are **SoC GPIO**, not module pad numbers; exact native pad IDs are in `profile.json`.

| Feature / software service | Physical interface | GPIO / address | Current boundary |
|---|---|---|---|
| AMOLED QSPI / LVGL | U9 → J3 | CS9, SCK10, D0–D3 11–14, RST21, OE_N41, VCI42 | Screen power/logic/init HOLD; write-only buffer, TE only TP9, not GPIO |
| Capacitive touch | J3 through isolation resistors | SDA47/SCL48, INT1/RST2 | R48–R51 DNP; controller address and voltage/init not qualified |
| RIO push-to-talk / scroll | J9 ↔ crown R33 | press4, A38, B5 | Active-low; new paired harness; mechanical qualification pending |
| Continue/stop, volume | SW4/SW5 | plus39, minus40 | Active-low; digital light sleep candidate only |
| Internal BOOT / USB-C | SW/USB | BOOT0, D−19, D+20 | BOOT0 not crown press; USB-C flash/serial path must be verified |
| Microphone / ASR / PTT | U6 + U11/U12 | BCLK6, WS7, DATA8 | 1.8V microphone, LR strap low; measured I²S alignment pending |
| Speaker / TTS / music | U7 → J7 | BCLK15, WS16, DATA17; amp enable U13 P0 | R32 DNP; BTL output J7 P/N, not ground |
| Shared I²C | U4/U5/U8/U13, J5, J3 | SDA47, SCL48 | Controlled bus and separate power/population checks |
| Raise/shake, steps | LSM6DS3TR-C U5 | I²C 0x6A (SA0 low), INT1 GPIO18 | Sensor acquisition/calibration + interrupt policy not yet physical |
| Battery | MAX17048 U4 | I²C 0x36, ALERT_N TP8 only | Voltage/SOC, not charge/discharge current; thermal HOLD |
| Vibration / reminders | DRV2605L U8 → J8 | I²C 0x5A, J8 HAP_P/HAP_N | Motor and haptic calibration remain real hardware validation |
| Heart rate | MAXM86161A PPG R29 via J5 | I²C 0x62, no dedicated IRQ to MCU | R29 supply DNP; real HR algorithm/driver present, blood oxygen/sleep not equivalent to validated sensors |
| GPS / local workouts | J6 → thin GNSS candidate | UART2 RX=GPIO44, default 9600, U13 P1 sleep gate | RX-only; R30 DNP, no TX/PPS GPIO; new external module and RF pending |
| Wi-Fi/BLE / Agent / phone | ESP32-S3 module + coax antenna | Internal radio | Antenna placement, physical phone connection pending |
| Sleep / wake | keys & IMU | GPIO4 EXT1 candidate; GPIO4/39/40 digital light candidate | No physically qualified wake source; no automatic sleep/pin init in compile-only target |

The module IO35/36/37 are used by octal PSRAM; IO3/45/46 are unconnected strap-related inputs; IO43/TXD0 is unconnected. TE and the fuel alert are test pads, not mapped interrupts. The U9 SN74AXC8T245 controls use DIR1=H, DIR2=L, which selects A→B on both groups (TI functional table). This is a write-only display path, not a bidirectional panel readback path. Do not fabricate MISO or TE GPIOs.

## Paired crown wiring

J9 and crown J1: **1=E/press, 2=B, 3=A, 4=C/GND**. The old R32 crown A1/E3 order is not compatible. The crown push GPIO4 is a non-strap RTC input. GPIO39/40 are not RTC EXT1; shallow sleep can use digital GPIO wake only with the power-domain/release/restart checks. All wake candidates require explicit real-board qualification. The current compile-only target still does not construct or enable a real BSP.

## Population gates

No pin map authorizes a screen, charger, sensor, GPS, microphone or speaker to be energized. Keep the existing isolation DNPs, especially screen FPC / rail and touch options, R7/R10 charging, R29 PPG, R30 GNSS and R32 amplifier. Use a paired exact physical board and verified battery/NTC, panel sequencing, assembly and RF before any hardware run. See [hardware README](../../../../hardware/README.md).
