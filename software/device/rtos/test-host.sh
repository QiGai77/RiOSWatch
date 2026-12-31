#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
g++ -std=c++17 -O2 -pthread -Itests/shim -Ifirmware -I../../include ../../src/services/rio_local_music.cpp firmware/rio_rtos_runtime.cpp firmware/rio_voice.cpp firmware/rio_power.cpp ../../src/services/rio_fitness.cpp tests/runtime_host.cpp -lcrypto -o "$out/runtime"
"$out/runtime"
"$out/runtime" invalid_prefs
"$out/runtime" ptt_stress
"$out/runtime" speaker_alert
"$out/runtime" music_voice_block
"$out/runtime" power_idle
"$out/runtime" long_gap
"$out/runtime" clock_queue_race
"$out/runtime" gateway_start_retry
"$out/runtime" prefs_retry
"$out/runtime" prefs_permanent_failure
"$out/runtime" fitness_retry
"$out/runtime" fitness_permanent_failure
g++ -std=c++17 -O2 -Ifirmware tests/connect_host.cpp -o "$out/connect"
"$out/connect"
g++ -std=c++17 -O2 -Ifirmware tests/voice_http_host.cpp -o "$out/voice_http"
"$out/voice_http"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_board_bsp.cpp tests/board_host.cpp -o "$out/board"
"$out/board"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_ota.cpp tests/ota_host.cpp -lcrypto -o "$out/ota"
truncate -s 2800000 "$out/fixture.bin"
python3 scripts/ota_manifest.py --board RIO-S3-TEST --build 101 --secure-version 3 \
  --image "$out/fixture.bin" --out "$out/manifest.bin"
"$out/ota" "$out/manifest.bin"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_power.cpp tests/power_host.cpp -o "$out/power"
"$out/power"
g++ -std=c++17 -O2 tests/wake_candidate_host.cpp -o "$out/wake_candidate"
"$out/wake_candidate"
g++ -std=c++17 -O2 -Itests/shim -Ifirmware firmware/rio_sensor_hub.cpp tests/sensor_host.cpp -o "$out/sensors"
"$out/sensors"
g++ -std=c++17 -O2 -pthread -I../../include -Itests/gateway_shim -Itests/shim -Ifirmware firmware/rio_esp_gateway.cpp tests/gateway_host.cpp -lcrypto -o "$out/gateway"
"$out/gateway"
"$out/gateway" services_memory_recovery
"$out/gateway" slow_document_control
"$out/gateway" slow_image_control
"$out/gateway" image_error
"$out/gateway" image_oom
"$out/gateway" task_receipts
"$out/gateway" slow_weather_control
"$out/gateway" control_priority
"$out/gateway" schedule_identity
"$out/gateway" schedule_timeout
"$out/gateway" plan_uncertain
"$out/gateway" snapshot_mime
"$out/gateway" reject_disconnect
"$out/gateway" phone_priority
"$out/gateway" phone_inflight_priority
g++ -std=c++17 -O2 -pthread -Ifirmware ../../tests/r30_power_smoke.cpp -o "$out/r30_power"
"$out/r30_power"
g++ -std=c++17 -O2 -pthread -I../../tests/fixtures/r30-wire -Ifirmware firmware/rio_r30_wire.cpp ../../tests/r30_wire_smoke.cpp -o "$out/r30_wire"
"$out/r30_wire"
g++ -std=c++17 -O2 -I../../include -Ifirmware firmware/rio_ppg.cpp firmware/rio_sensor_hub.cpp ../../tests/ppg_smoke.cpp -o "$out/ppg"
"$out/ppg"
g++ -std=c++17 -O2 -pthread -I../../tests/fixtures/ppg-wire -I../../tests/fixtures/r30-wire -I../../include -Ifirmware firmware/rio_ppg_wire.cpp ../../tests/ppg_wire_smoke.cpp -o "$out/ppg_wire"
"$out/ppg_wire"
g++ -std=c++17 -O2 tests/waveshare_scale_host.cpp -o "$out/waveshare_scale"
"$out/waveshare_scale"
g++ -std=c++17 -O2 tests/waveshare_peripherals_host.cpp -o "$out/ws146_peripherals"
"$out/ws146_peripherals"
python3 scripts/test_target_manifest.py
python3 scripts/test_firmware_budget.py
python3 scripts/test_compact_visual_assets.py
python3 scripts/test_waveshare_selftest.py
