# Waveshare ESP32-S3-Touch-LCD-1.46

Single supported hardware baseline for RiOS development. Official [documentation](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46) and [vendor examples](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.46/tree/363332185e07142e786e64c4cbee5c6c1ea43623).

| Component | Board |
|---|---|
| Processor | ESP32-S3R8, 16 MB flash, 8 MB octal PSRAM |
| Screen | 1.46-inch 412 脳 412 IPS, SPD2010 QSPI |
| Touch | SPD2010 I虏C, INT GPIO4; TCA9554 expander |
| Sound | On-board I虏S mic and PCM5101 speaker |
| Other | QMI8658 IMU, PCF85063 RTC, microSD, USB-C, battery interface |
| Controls | BOOT (short press home, hold voice), touch controls; power key remains separate |

No rotary encoder, heart-rate sensor, GPS chip or vibration motor is assumed. These features require external data or optional accessories. No custom PCB, BOM, Gerber or assembly work is part of the active project.

## Firmware boundary

The same native LVGL UI, chat, task state and Pi Durable gateway remain. The device port renders native LVGL objects in the existing 466 脳 466 design coordinate space and the BSP maps pixel rectangles to the physical 412 脳 412 panel with matching touch coordinates. This is not a screenshot simulator. The panel driver comes from the vendor-pinned example (Espressif copyright, Apache-2.0); Qi's RiOS code remains MIT.

Implemented: physical display initialization and DMA transfer, bounded touch reads, BOOT input, backlight, NVS preferences, battery voltage acquisition, QMI8658 acceleration (level app), optional authenticated gateway and I虏S capture/playback path. UI pack is a separately provisioned read-only flash partition and validated by SHA-256 before use. Firmware falls back to native basic UI if the pack is absent. RTC synchronization uses system time/NTP; direct RTC, calibrated step counting, microSD, and physical battery/voice calibration are follow-up work. Sensor availability is not faked.

## Build (not flash)

From software/ with Arduino CLI, ESP32 core 3.3.11, and pinned LVGL:

```bash
export RIO_LVGL_DIR="$(bash scripts/bootstrap_lvgl.sh)"
bash device/rtos/build-rtos.sh . build-waveshare
```

The canonical firmware entry point is device/rtos/waveshare_146/waveshare_146.ino. CI compiles real board software; no automatic flashing. CI only compiles. Do not flash until a board is available and display, touch, boot, audio, power and storage bring-up has been checked. The linker's evidence is not a hardware release certificate.

The 16 MB partition table reserves 0x820000 for the original rio_svg_assets.bin; the build evidence records exact size/hash. Provision only on a dedicated board after backing up factory flash, never auto-format existing media. Do not reuse the old custom-PCB OTA or GPIO map. Credentials are read privately from dedicated NVS partition rio_cfg at 0xfe0000. The owner can prepare a private image with device/rtos/scripts/provision_waveshare.py and Espressif nvs_partition_gen.py (SSID/password/token entered locally, CA provided as PEM). Do not commit it; the local config image is not encrypted at rest by default. Physical flashing, calibration and interactive pairing remain pending. No paid model call is needed for host tests.

## Product software

Agent-first launcher: Agent, Everyday, Connected and Tools. The board exposes 22 relevant applications, with explicit remote-service cues; it hides heart rate, health history, workout/GPS, noise meter, unprovisioned local music and unprovisioned mini-apps. BOOT short press returns home, long press talks. On-board ADC reports voltage only. The original reference profile remains isolated for host regression. Run the actual LVGL host with --waveshare to test the same policy.

The board-specific BSP is isolated in bsp/; firmware/ contains the shared runtime and service clients. Legacy custom-board PPG and power-wire drivers are excluded from the active target source manifest; they retain software regression coverage only.
