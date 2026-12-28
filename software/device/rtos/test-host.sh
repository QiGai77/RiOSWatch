#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
g++ -std=c++17 -O2 -pthread -Itests/shim -Ifirmware -I../../include ../../src/rio_local_music.cpp firmware/rio_rtos_runtime.cpp firmware/rio_voice.cpp firmware/rio_power.cpp ../../src/rio_fitness.cpp tests/runtime_host.cpp -lcrypto -o "$out/runtime"
"$out/runtime"
"$out/runtime" invalid_prefs
"$out/runtime" ptt_stress
g++ -std=c++17 -O2 -Ifirmware tests/voice_http_host.cpp -o "$out/voice_http"
"$out/voice_http"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_board_bsp.cpp tests/board_host.cpp -o "$out/board"
"$out/board"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_ota.cpp tests/ota_host.cpp -lcrypto -o "$out/ota"
"$out/ota"
g++ -std=c++17 -O2 -Ifirmware firmware/rio_power.cpp tests/power_host.cpp -o "$out/power"
"$out/power"
g++ -std=c++17 -O2 -Itests/shim -Ifirmware firmware/rio_sensor_hub.cpp tests/sensor_host.cpp -o "$out/sensors"
"$out/sensors"
g++ -std=c++17 -O2 -Itests/shim -Ifirmware -I../../include firmware/rio_ws143c_power.cpp tests/ws143c_board_host.cpp -o "$out/ws143c_board"
"$out/ws143c_board"
g++ -std=c++17 -O2 -pthread -I../../include -Itests/gateway_shim -Itests/shim -Ifirmware firmware/rio_esp_gateway.cpp tests/gateway_host.cpp -lcrypto -o "$out/gateway"
"$out/gateway"
python3 scripts/test_target_manifest.py
