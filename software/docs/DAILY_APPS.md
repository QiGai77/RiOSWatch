# Native RiOS daily apps and board contract

This increment extends the existing native LVGL watch without changing the approved
RIO home. It is not a flashed watch or a medical device.

* **Calculator**: keypad, four operations, decimal, clear and divide-by-zero/overflow
  handling. Standard pocket-calculator left-to-right arithmetic; no expression parser.
* **Flashlight**: actual white OLED UI surface, off on leave; driver may temporarily
  maximize panel output via the board hook. No flashlight LED assumed.
* **Quick controls**: volume mute, DND notification banner suppression, brightness
  setting only with a configured board display callback. Alarms/timers still alert
  under DND; hardware output is optional, a screen reminder otherwise.
* **Health / local sensor data**: typed presence flags, range validation, five-second
  expiry. Heart rate, SpO2 and daily step counts are shown only when an actual BSP
  submits valid measurements. No waveform algorithm, clinical accuracy or fabricated values.
  Level, noise dBFS and battery prefer fresh local sensor measurements.
* **Agenda**: existing calendar month + upcoming owner-imported event list. No automatic
  access to an external calendar; update via authenticated owner gateway, or clear.
* **Weather**: existing Open-Meteo selection and fetch; native Refresh reuses only an
  explicitly selected location from the owner-local gateway. No automatic GPS.
* **Music / notices**: preserve authenticated track controls and local media service;
  preserve owner-pushed notifications and read state. This is not streaming-service
  integration or automatically reading the phone OS notification database.

## Board interface
`rio_app_set_local_sensors(const RioLocalSensors*)` is UI-thread-only. Input absent
/null clears readings. Set mask bits only after actual measurement; one sample replaces
the preceding sample. `rio_app_set_daily_capabilities` reports driver's usable
brightness, alarm output and settings storage. A failed driver must not report success.
Daily preferences use a versioned 20-byte binary record with CRC via
`rio_daily::prefs_encode/decode`; storage callbacks must reject corrupt records without
silently overwriting them. The last civil-day field suppresses duplicate alarms after
restart. The host explicitly configured `--settings PATH` retains atomic V2 persistence
and can import an existing V1 record. Deep sleep requires real RTC/clock reconciliation;
actual wake and sound/vibration depend on paired board implementation.

## Authenticated owner-local gateway
All calls keep the existing Authorization: Bearer and X-RIO-Session headers.
Body values below are example fixtures, not actual user records.

| Endpoint | Method | Body |
|---|---|---|
| /v1/watch/weather/search | POST | `{"city":"Example city"}` |
| /v1/watch/weather/forecast | POST | owner-selected `{"latitude":12.34,"longitude":56.78,"label":"Example"}` |
| /v1/watch/weather/refresh | POST | `{}` (409 if no explicit location selected) |
| /v1/watch/calendar/replace | POST | `{"events":[{"id":"event1","title":"Example","starts_at":1798280700,"ends_at":1798281000}]}` |
| /v1/watch/calendar | GET | No body; up to four non-ended event summaries |
| /v1/watch/calendar/clear | POST | `{}` |

Event timestamps are Unix UTC seconds; native display adds the supplied local UTC
offset. The list is limited to 32 events and held in process RAM, not a permanent
calendar store. Re-import after gateway restart. Existing authenticated notification
and media endpoints remain unchanged. No consentless uploads.

## Tests and limits
CMake `daily_apps_smoke` uses the actual native LVGL framebuffer/touch pipeline
and explicit local fixture sensor inputs. `daily_wire_smoke` executes the MCU JSON
snapshot decoder on host. The service tests execute actual localhost HTTP with an
injected deterministic weather fixture and explicit calendar data. The live
Open-Meteo request to a public test coordinate failed in this cloud environment
with provider unavailable; the real HTTPS adapter remains, but this is not evidence
of live weather availability. No real physical health sensor, panel brightness,
alarm actuator, smartphone OS notification/camera integration or medical validation.
