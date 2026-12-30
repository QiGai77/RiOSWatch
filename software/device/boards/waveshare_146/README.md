# Waveshare ESP32-S3-Touch-LCD-1.46

Single supported hardware baseline for RiOS development. Official [documentation](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46) and [vendor examples](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.46/tree/363332185e07142e786e64c4cbee5c6c1ea43623).

| Component | Board |
|---|---|
| Processor | ESP32-S3R8, 16 MB flash, 8 MB octal PSRAM |
| Screen | 1.46-inch 412 × 412 IPS, SPD2010 QSPI |
| Touch | SPD2010 I²C, INT GPIO4; TCA9554 expander |
| Sound | On-board I²S mic and PCM5101 speaker |
| Other | QMI8658 IMU, PCF85063 RTC, microSD, USB-C, battery interface |
| Controls | BOOT (short press home, hold voice), touch controls; power key remains separate |

No rotary encoder, heart-rate sensor, GPS chip or vibration motor is assumed. These features require external data or optional accessories. No custom PCB, BOM, Gerber or assembly work is part of the active project.

## Firmware boundary

The same native LVGL UI, chat, task state and Pi Durable gateway remain. The device port renders native LVGL objects in the existing 466 × 466 design coordinate space and the BSP maps pixel rectangles to the physical 412 × 412 panel with matching touch coordinates. This is not a screenshot simulator. The panel driver comes from the vendor-pinned example (Espressif copyright, Apache-2.0); Qi's RiOS code remains MIT.

Implemented: physical display initialization and DMA transfer (with 4-pixel SPD2010 X-axis area rounding), bounded touch reads, BOOT input, backlight and panel sleep (`disp_on_off`) blanking, NVS preferences, battery voltage acquisition, QMI8658 acceleration (level app), optional authenticated gateway (with Wi-Fi modem sleep) or Wi-Fi-only NTP/RTC clock sync, and I²S capture/playback path. UI pack is a separately provisioned read-only flash partition and validated by SHA-256 before use. Firmware falls back to native basic UI if the pack is absent. The PCF85063A is read as UTC only after this firmware has written a verified NTP timestamp and a marker in its RTC RAM byte; STOP, oscillator-stop, malformed BCD, invalid dates and foreign/uninitialized timestamps are rejected. Valid RTC time restores the system clock at offline boot. SNTP callbacks only signal the sensor worker to synchronize the chip over the shared I2C mutex; no synthetic time or uncontrolled RTC writes.

TF uses native 1-bit SDMMC (GPIO14 CLK, GPIO17 CMD, GPIO16 D0; TCA9554 P2/EXTEND_IO3 keeps DAT3 high, per V2.0 schematic). Mount failures never format media. Local music scans only /rios/music on the card at boot, up to 128 directory entries and 32 canonical 24 kHz mono 16-bit PCM WAV tracks; the local-music entry appears only if a supported track and speaker are available. Media is opened read-only; reinsertion requires reboot. Voice playback preempts local music through the existing audio worker. Offline alarm/timer uses a bounded generated dual-pip PCM tone on the same worker-owned PCM5101 speaker, even without gateway credentials. Voice capture/playback takes priority; mute/dismiss stops tone. No vibration output is claimed.

Display dims after 15 s and blanks after 30 s of inactivity (except active conversation/approval/alerts/flashlight); a confirmed touch wakes it without dispatching the same gesture to the UI. BOOT, a debounced physical PWR press and acquired IMU shake events also wake it. A held PWR key at boot is ignored; PWR does not request shutdown or alter the battery latch. The panel DMA completion wait is bounded and a failure latches the display off without reusing the DMA scratch memory. ADC reports a median of five voltage readings, not a charge percentage. Idle UI polling changes from 10 ms to 60 ms; no battery capacity or energy-saving number is claimed without actual current measurement. A newly due, previously authorized generic offline reminder can wake the LCD once while idle (unless DND is enabled); it does not trigger the local alarm speaker or prevent subsequent idle blanking. No deep sleep, power-latch behavior change, calibrated step counting, raise-axis calibration, battery/voice calibration or hardware result is claimed.

## Build (not flash)

From software/ with Arduino CLI, ESP32 core 3.3.11, and pinned LVGL:

```bash
export RIO_LVGL_DIR="$(bash scripts/bootstrap_lvgl.sh)"
bash device/rtos/build-rtos.sh . build-waveshare
```

The canonical firmware entry point is device/rtos/waveshare_146/waveshare_146.ino. CI compiles real board software; no automatic flashing. CI only compiles. Do not flash until a board is available and display, touch, boot, audio, power and storage bring-up has been checked. The linker's evidence is not a hardware release certificate.

The 16 MB partition table reserves 0x820000 for the original rio_svg_assets.bin; the build evidence records exact size/hash. Provision only on a dedicated board after backing up factory flash, never auto-format existing media. Do not reuse the old custom-PCB OTA or GPIO map. Credentials are read privately from dedicated NVS partition rio_cfg at 0xfe0000. The owner can prepare a private image with device/rtos/scripts/provision_waveshare.py and Espressif nvs_partition_gen.py (SSID/password/token entered locally, CA provided as PEM; pass `--wifi-only` to provision only Wi-Fi credentials for NTP/RTC clock sync without a gateway). Do not commit it; the local config image is not encrypted at rest by default. Physical flashing, calibration and interactive pairing remain pending. No paid model call is needed for host tests.

## Resource evidence

The pinned build uses English Arduino CLI output. Keep the matching compile.log for certification.
The resources table in target-build-evidence.json compares with [the 0.2.0 build](https://github.com/QiGai77/RiOSWatch/actions/runs/52734575290).
The linked program and actual OTA image each have 8192 bytes of cumulative growth allowance.
Static RAM has 2048 bytes. The UI pack must fit its 0x7C0000-byte partition at offset 0x820000.
Changes to these limits require a new measured baseline and a rationale. Static RAM headroom
does not predict runtime heap availability.

The optional schema-1 perf object reports byte counts for internal 8-bit heap (internal_free,
internal_min, internal_largest), free external RAM (psram_free), and last sampled minimum
unused task stack (ui_stack, voice_stack, sensor_stack). A zero stack value can also mean
no sample yet. ui_overruns and dropped_inputs are cumulative counters. Compare snapshots
from the same boot. The collector accepts older frames without perf. These observations
require a physical board and say nothing about battery life.

## Product software

Agent-first launcher: Agent, Everyday, Connected and Tools. The board exposes 22 relevant applications, or 23 with supported local WAV media and an initialized audio path. It hides heart rate, health history, workout/GPS, noise meter, unprovisioned local music and unprovisioned mini-apps. BOOT short press returns home, long press talks. On-board ADC reports voltage only. The calendar uses the working native LVGL calendar widget with local date/month even when the gateway agenda is unavailable. Remote music buttons are disabled without a live selected source; local music also has a stop control. The level app only shows valid local accelerometer data on Waveshare, and suppresses tilt while moving; remote phone accelerometer data cannot masquerade as this board's sensor. The original reference profile remains isolated for host regression. Run the actual LVGL host with --waveshare to test the same policy.

The board-specific BSP is isolated in bsp/; firmware/ contains the shared runtime and service clients. Legacy custom-board PPG and power-wire drivers are excluded from the active target source manifest; they retain software regression coverage only.

## Read-only board self-test (physical board required)

Once the owner has deliberately flashed a reviewed image, use its explicit USB CDC port with `python device/rtos/scripts/waveshare_selftest.py --port COM7 --output test-report.json` (replace COM7 with the actual port, requires pyserial). Or send `rios-selftest` followed by a newline in a 115200 baud serial monitor. The firmware returns bounded JSON prefixed `RIO_SELFTEST`, at most once per second. The collector reassembles fragmented serial reads and accepts only a complete bounded line, rejecting overlong frames and duplicate fields. The command accepts LF or trailing CRLF only. It reads board/runtime observations only: successful panel flushes, errors, actual contact reports, BOOT/PWR state, IMU/RTC validity, fresh battery voltage, TF mount/capacity at boot, supported WAV count, and availability of audio/gateway workers. It never formats, writes configuration, exposes credentials, sends requests, flashes or executes arbitrary commands. Absent readings stay null or false; configuration/worker flags are not proof of acoustic playback or a real model account.

Touch report validation: the SPD2010 HDP point payload must contain complete six-byte records with valid unique IDs; zero weight is an explicit finger lift. Truncated, unknown or malformed point frames and coordinate-less gesture packets cancel the current LVGL gesture rather than synthesizing a click. The framing is consistent with the [Espressif SPD2010 driver](https://github.com/espressif/esp-iot-solution/blob/master/components/display/lcd_touch/esp_lcd_touch_spd2010/esp_lcd_touch_spd2010.c). Host fixtures exercise corrupted reports and real LVGL press/cancel/recovery; physical touch and gesture capture remain board bring-up checks.

Gateway reconnect: a known Wi-Fi interruption or explicit Arduino HTTP read timeout (including a partial response) can temporarily retain only bounded generic cue and reminder replay metadata. Rebinding requires the same authenticated remote epoch. HTTP rejection, TLS/clock failure, malformed snapshots and changed remote epochs revoke that metadata. The exact MCU worker host fixtures exercise these transitions; physical Wi-Fi impairment remains a bring-up test.

Physical acceptance: verify panel image and all four touch edges, then touch wake without unintended action; test BOOT press/hold and PWR wake, inertial shake while stationary and walking, RTC retention after USB removal with RTC backup, FAT media and one canonical WAV, alarm/timer sound and dismissal during local music/voice, measured battery voltage against a meter, and gateway reconnect on actual Wi-Fi. The board's display/host tests additionally exercise all 22 offline app routes and circular touch rejection at 412 × 412; this still uses the established logical 466 coordinate design. Do not equate simulated/host/compiled results with physical success.
