#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
python3 tests/product_version.py
export NO_PROXY=localhost,127.0.0.1,::1
export no_proxy="$NO_PROXY"
export RIO_BUILD_DIR="${RIO_BUILD_DIR:-$PWD/build-host}"
RIO_JSON_DIR="$(bash scripts/bootstrap_gateway_json.sh)"
export RIO_JSON_DIR
bash scripts/build_host.sh -DRIO_ENABLE_GATEWAY=ON -DRIO_JSON_DIR="$RIO_JSON_DIR" \
  -DRIO_ENABLE_MINI_APPS=ON -DCMAKE_CXX_FLAGS_RELEASE=-O2 -DCMAKE_C_FLAGS_RELEASE=-O2
export RIO_TEST_FRAME_EXE="$RIO_BUILD_DIR/rios_watch"
bash device/rtos/test-host.sh
PYTHONPATH=.:gateway:companion:companion/connect:services/document_preview \
  python3 -m unittest -v gateway/test*.py gateway/*/test*.py services/test*.py \
  services/*/test*.py companion/test*.py companion/connect/test*.py
python3 -m unittest discover -s gateway/connectors/tests -v
# Worker and weather tests must exercise the actual built asset module, not
# silently skip because the generated file is missing.
(cd simulator/web && node build.mjs && node --test \
  tests/media-local.test.cjs tests/weather-memory.test.mjs tests/worker.test.mjs)
