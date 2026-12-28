<h1 align="center">RiOS Watch 0.1.0</h1>
<p align="center">Your personal agent, within reach.</p>
<p align="center"><a href="README.md">中文</a> · <a href="#quick-start">Quick start</a> · <a href="#roadmap">Roadmap</a> · <a href="LICENSE">MIT</a></p>
> **Hardware direction:** RiOS is now a software-first Agent watch for the off-the-shelf Waveshare ESP32-S3-Touch-LCD-1.46 (412 × 412 IPS). Custom PCB work is discontinued; previous designs remain in Git history. Hardware bring-up pending. [Board and build guide](device/boards/waveshare_146/README.md).


RiOS is an **agent-first round-watch software prototype**. Delegate work by voice, execute on an authorized PC or private gateway, then review approvals, progress, screenshots and files on your wrist. ESP32-S3 runs the native LVGL/FreeRTOS interface; Pi Durable runs on the trusted host.

> The current host regression is green. Earlier local speech and ESP32-S3 compile-only measurements remain historical evidence; the latest firmware needs a new target compile. Real watch hardware, user accounts, physical sensors and paired phones have not completed acceptance testing. Do not flash the compile-only image onto an unqualified board.

[Product home and latest film](../README.en.md) · [Developer documentation](docs/README.md)

## What works

- Actual Pi Durable 1.12.0 SDK: persistent scoped sessions, DeepSeek by default, optional owner-authorized Codex subscription login, up to two separately authorized sequential steps with verified file outcomes.
- Optional resident faster-whisper and Piper, prewarming, bounded local-only IPC, no automatic paid fallback.
- Native task cards, review, cancel, verified attachments, PDF/Word/PPT/Excel/code/text/image previews.
- Existing Connect workflow for scoped computer terminal, workspace files and restricted device operations; separately authorized local device operator.
- Nine read-only GitHub/Gmail/Calendar/Drive actions. Real account credentials and authorization are not included.
- 22 applications grouped into Agent, Everyday, Connected and Tools. BOOT short press returns home, hold to talk. No on-board heart-rate or GPS claims, and battery voltage is not a fabricated fuel-gauge percentage.

**Local measurements:** mock network task control 535 → 5 ms; actual Pi/localhost second-step review 78.6 → 28.1 ms median; real CPU Chinese Small ASR 5.80 → 2.74 s median; Piper 1.45 → 0.44 s median. These are host measurements, not wearable-radio or real model inference benchmarks. See [watch latency](docs/0.1.0/WATCH-LATENCY.md), [resident speech](docs/0.1.0/VOICE-LATENCY.md), and [multi-step testing](docs/0.1.0/MULTISTEP.md).

## Architecture

Watch (ESP32-S3 / FreeRTOS / LVGL) ↔ authenticated private HTTPS gateway ↔ owner-hosted Pi, local speech workers, scoped device companion and read-only connectors. Pi never directly executes arbitrary device commands. Each tool proposal has an exact independent approval. Credentials are kept off the watch, and private file/connector contents are not automatically shared with the model.

[Architecture](docs/0.1.0/AGENT-ARCHITECTURE.md) · [Pi gateway](gateway/pi_agent/GATEWAY.md) · [Voice configuration](gateway/LOCAL_VOICE.md)

## Quick start

Run the commands from the repository’s `software/` directory. Python 3.12 and Node.js ≥22.19 are required. Supply your own authorized DeepSeek credentials through your local secret store; configure speech assets separately.

```bash
python3 -m venv build-venv
source build-venv/bin/activate
python -m pip install -r requirements-v3.txt
npm --prefix gateway/pi_agent ci --ignore-scripts
export RIO_GATEWAY_TOKEN="$(python -c 'import secrets; print(secrets.token_urlsafe(32))')"
python rios.py --workspace "$HOME/RiOS-data" --documents --agent-engine pi
```

For local resident speech, prepare the engine/model files and configure the paths described in [Local speech](gateway/LOCAL_VOICE.md), then set `RIO_ASR_RESIDENT=1`, `RIO_TTS_RESIDENT=1` and `RIO_VOICE_PREWARM=1`. No automatic model downloads or paid API fallback.

[Windows Connect](companion/connect/README.md) · [Android companion](companion/android/) · [Connectors](gateway/connectors/README.md) · [Web simulator](simulator/web/README.md)

## Build & test

Linux/WSL needs CMake, GCC/G++, libcurl and OpenSSL headers; document conversion also needs local converters. Dependencies are pinned.

```bash
bash scripts/verify-ci.sh
npm --prefix gateway/pi_agent test
bash device/rtos/test-host.sh
export RIO_LVGL_DIR="$(bash scripts/bootstrap_lvgl.sh)"
bash device/rtos/build-rtos.sh . build-rtos
```

Latest [host regression](https://github.com/QiGai77/RiOS-Watch/actions/runs/52060244786): 160 Python, 30 native LVGL, 8 actual Pi SDK, 16 connector and 12 web fixture tests passed alongside FreeRTOS host and native integration checks. The fixed Chinese fixture passed in all 10 samples; a randomized synthesized loopback also had a recognition miss, so real-world speech accuracy is still unqualified.

Historical ESP32-S3 build used Arduino CLI 1.6.1, core 3.3.11. The earlier compile-only program was 2,855,279 bytes (68% of 4 MiB), static RAM 199,072 bytes. [Exact source and build evidence](docs/0.1.0/watch-target/target-build-evidence.json). Never treat a successful compilation as hardware qualification.

## Current stability updates

Lost-touch cancellation prevents erroneous taps; provider failures become terminal and reapproval is required for retries; revision-guarded owner memory prevents stale edits/deletes. Power and MAXM86161A drivers stay disabled until verified hardware is installed. [Hardware source](device/boards/waveshare_146/README.md) is the active development platform; actual board validation pending.

## Roadmap

1. Lower speech first-response latency and lightweight local commands.
2. Owner-controlled persistent personal memory and proactive task/reminder notifications, with deletion and quiet hours.
3. Full authorized screen-operation loops for PC Computer Use and approved Android apps, including safe scope, screenshots, confirmation and stop.
4. Real hardware, connectivity, audio and power acceptance.
5. Later: consented live camera/audio conversation and recognition, starting with an authorized phone camera before choosing watch camera hardware.

Basic time, media, notification and fitness capabilities stay simple. Full desktop/phone visual agent operation and proactive personal reasoning are not yet implemented.

## Credits & license

[MIT](LICENSE). Based on [Oriole](https://github.com/el/oriole), preserving Eliz and HaloWatch/PopaSpinka attribution. Thanks to [LVGL](https://github.com/lvgl/lvgl), [Pi](https://github.com/earendil-works/pi), and the open source community. See [artwork credits](docs/ARTWORK-CREDITS.md); third-party models are separately provisioned under their respective licenses.
