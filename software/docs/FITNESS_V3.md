# Native workout, GNSS and health history
No actual user coordinates or health data are included. All tests use explicit synthetic
NMEA and fixture measurements. This is not an approved medical, clinical or safety
navigation device.

## Real software
- Independent bounded parser accepts checksum-validated NMEA RMC and GGA with the same
  UTC second. Requires valid date, active RMC, GNSS/differential/RTK quality, >=4 satellites,
  HDOP <=6 and matching positions; rejects malformed, stale, simulated/no-fix sentences.
  Local and separately authorized paired GPS use the same typed quality contract; do not
  invent missing HDOP/satellite values from a phone location API.
- Native Workout page supports walking/running/cycling, indoor timed sessions (no fake
  distance), explicitly choosing a configured local or paired GPS source, Start, Pause,
  Resume, Finish and local History with route sketches. GPS request is returned only
  while an owner-started session is running. No GPS feed is accepted while idle or paused,
  and no background tracking before Start. Losing configured source pauses the session.
- Actual Haversine distance, reported speed or segment speed, average elapsed-time pace
  per recorded kilometre, 4m noise threshold, timestamp/maximum speed check, five-second
  fix expiry and explicit gap markers. Gaps imply partial distance/pace. No route segment
  joins across gaps. Up to 96 route points, adaptive reduction at capacity; total
  measured distance continues independently. Three completed sessions retained.
  The route drawing is a local geometric sketch, not a map or live navigation.
- Health History uses owner-enabled logging only. Existing masked local PPG/step reports
  are validated and sampled no more often than every 15 minutes (96-record ring).
  No fresh sensor report means no new sample; historical readings include their timestamp.
  SpO2 outside 50–100%, heart rate outside 20–250 bpm, invalid step count and nonfinite
  inputs rejected. Workout step delta is shown only while source counters remain
  monotonic and in the same civil day; a pause/counter reset invalidates that delta.
- Sleep intervals require explicit health logging and individually validated actual BSP
  classifier estimates with definite interval, stage and confidence. Unknown stage is
  not counted. Overlap, low confidence, invalid dates and future data rejected. The
  latest 24-hour reported sleep duration counts only supplied, non-overlapping estimates;
  no data shows unavailable, not zero. The firmware does not infer medical sleep stages
  or measurement quality from no sensors. Requires a real sensor/algorithm.
- Health logging stays OFF after reboot. No network upload of coordinates, routes or
  private health history. Explicit two-step clear disables logging and clears all local
  fitness records. Data remains identifiable on disk until owner removes storage; NVS
  encryption and secure erasure must be configured separately at device level.

## BSP and storage
`include/rio_fitness.h` is hardware neutral. `NmeaParser` runs on a producer thread,
`rio_app_set_gps_sources` declares only configured and owner-authorized availability,
`rio_app_fitness_requested_gps` controls the source during recording. Transfer validated
`RioGpsFix` values by copy to the UI task before calling `rio_app_submit_gps_fix_scoped` with the exact nonzero UI
`rio_app_fitness_requested_generation()`. The generation invalidates on pause/stop/resume
so queued previous-session values fail closed.
Use `rio_app_set_local_sensors` for real heart/SpO2/step masks, and
`rio_app_fitness_submit_sleep` for actual classifier output (not raw motion guesses).
BSP must enforce physical device authorization, fresh observations and source transition
synchronization. Old queued fixes are invalid after leaving/reselecting a source.

The fixed 6144-byte RFT3 record uses explicitly encoded little-endian fields, bounded
counts, date/range validation, zero padding and CRC32; load rejects corrupt records.
No active workout or logging permission is restored. `rio_app_fitness_revision` changes
on completed records; encode/restore on the UI task, copy immutable record to storage
worker. Do not overwrite invalid storage on boot. Use owner-selected NVS configuration
only. Native Linux hosts expose `--fitness-file PATH`, disabled by default, read/write
only that regular single-link file, use a 0600 temporary file and atomic replacement;
reject external edits and corrupt data. Save on headless interactive command boundaries
or X11 revision changes. Interrupted active sessions are not persisted; one owner
process should own the file at a time. The record is not encrypted by this module.

## Acceptance
`fitness_core_smoke`: pure C++ NMEA, source gate, motion distance, expiry, jump rejection,
pause, route gap/compaction, permissioned logging, sleep overlap and CRC tests.
`fitness_native_smoke`: real LVGL touch, route/history rendering, local storage and fresh
app restoration with synthetic test fixtures. Target hardware, GNSS RF, actual steps,
PPG accuracy, sleep classifier, energy use and actual phone GNSS transport require
physical hardware and owner consent.
