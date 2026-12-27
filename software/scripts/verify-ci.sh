#!/usr/bin/env bash
# Host/fixture regression only: no account credentials or live provider calls.
set -euo pipefail
cd "$(dirname "$0")/.."
export RIO_PI_ENABLE_LIVE=0
export RIO_JOBS="${RIO_JOBS:-2}"
export RIO_BUILD_DIR="${RIO_BUILD_DIR:-$PWD/build-host}"
export PYTHONPATH=".:gateway:companion:companion/connect:services/document_preview"
export NO_PROXY=localhost,127.0.0.1,::1
export no_proxy="$NO_PROXY"
npm --prefix gateway/pi_agent ci --ignore-scripts --no-audit --no-fund
npm --prefix gateway/pi_agent test
bash scripts/verify-v3.sh

# Real LVGL native process -> authenticated local Gateway -> pinned Pi fixture,
# owner reminders, phone filtering and external agent notice flows.
for test in pi_native personal_native task_alert_native phone_filter_native agent_notice_native; do
  python3 "tests/${test}_integration.py" "$RIO_BUILD_DIR/rios_watch"
done
