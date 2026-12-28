<h1 align="center">RiOS Watch</h1>

<p align="center"><strong>A watch that does the work.</strong><br>Give RIO a task on your wrist. Run it on your own trusted computer.</p>

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-25262b?style=flat" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-25262b?style=flat" alt="MIT License"></a>
</p>

<p align="center">
  <a href="README.md">简体中文</a> ·
  <a href="software/README.en.md">Get started</a> ·
  <a href="software/docs/launch/film.mp4">Product film</a> ·
  <a href="software/docs/launch/flow-interaction.mp4">FLOW concept demo</a> ·
  <a href="hardware/README.md">Hardware</a>
</p>

<p align="center">
  <a href="software/docs/launch/film.mp4"><img src="software/docs/launch/preview.gif" width="100%" alt="Previous native RiOS Watch interaction recording"></a>
</p>

RiOS is a personal-agent system for a round watch screen. Hold the crown to talk to RIO. Your private gateway handles inference and execution, while conversations, progress, approvals and verified results return to your wrist. Work can continue while you are away from your computer.

> **Development prototype.** The watch UI runs on a host and has ESP32-S3 target compilation evidence. The original demo above is captured native software, not footage of a physical watch. Custom PCB and physical peripherals remain subject to acceptance.

## What's new

- **A coherent native UI.** 466 × 466 LVGL screens, Google Sans, RIO expressions, flowing bezel rings and onboarding.
- **Smart Island.** Expandable tasks, approvals, completion and failure; live activity layouts for music, timers, notifications and calls.
- **Durable agent workflows.** Independent conversations, model routing, concurrent plans, precise approvals, cancellation and reconnect recovery.
- **80 native UI states.** Core experience, agent settings, apps and personalization; design fixtures and real local gateway integration are verified separately.

## Features

| | |
| :--- | :--- |
| **Personal Agent** | Voice or text, Pi Durable, OpenAI-compatible model options, history and personalization. |
| **Tasks & Island** | Parallel tasks, live progress, approvals, stop, retries and result attachments. |
| **Memory & Automations** | Private memory, scheduled reminders, quiet hours, hooks and task notifications. |
| **RiOS Connect** | Authorized workspace tasks and files; Android companion, notification and media protocols. |
| **Connectors & Skills** | Read-only GitHub, Gmail, Calendar and Drive queries; local MCP and Skills. |
| **Files** | PDF, Word, PowerPoint, Excel, text, code and image previews; paging, zoom and SHA-256 verification. |
| **Everyday Watch** | 28 application entry points, including clocks, weather, calendar, timers, music, calculator, flashlight and battery. |
| **Wellness & Mini Apps** | Fitness, GPS and health data interfaces; signed mini-app review, installation and local storage. |

[Original interaction gallery](images/README.md) · [Daily apps](software/docs/DAILY_APPS.md) · [Document preview](software/services/document_preview/README.md) · [Mini Apps SDK](software/sdk/miniapps/README.md)

## Architecture

```text
RiOS Watch                 Private gateway                     Authorized devices
LVGL · ESP32-S3  <------>  Session · Memory · Pi Durable  <---->  Computer / Android
Touch · Crown              Model routing · Voice · Tools       Local workspace
```

The watch handles immediate interaction and presentation; inference and execution stay on the authorized host. Model credentials remain off the firmware. Sensitive operations are exact-scoped, and host-side consent is independent of wrist approval. Connectors are read-only by default; unavailable devices and services show their actual status.

[Agent architecture](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [Build profiles & authorization](software/docs/0.1.0/BUILD-PROFILES.md) · [MCP](software/docs/0.1.0/MCP.md) · [Skills](software/docs/0.1.0/SKILLS.md) · [Automations](software/docs/0.1.0/AUTOMATIONS.md)

## Getting started

On Linux / WSL, install CMake, a C/C++ toolchain and Make to build the native watch host preview. The initial build downloads the pinned LVGL revision. Offline preview does not require a model key.

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

[Software documentation](software/README.en.md) · [Gateway setup](software/gateway/README.md) · [Local voice](software/gateway/LOCAL_VOICE.md) · [Hardware engineering](hardware/README.md)

## Repository

```text
software/
  device/rtos/   ESP32-S3 / FreeRTOS firmware
  src/           Native LVGL watch surfaces and apps
  gateway/       Private agent, memory and approval service
  companion/     Computer and Android companion protocols
  services/      Document preview and watch services
  sdk/           Mini Apps
hardware/        KiCad, BOM and engineering review
images/          Archived native interaction gallery
```

## Verification

| Scope | Status |
| :--- | :--- |
| 80 native UI states | LVGL rendering tests passed; design states use fixtures. |
| Local gateway integration | Approval, task cancellation, attachments, schedules and restart recovery passed. |
| Host regression / ESP32-S3 | GitHub Actions passed for the software commit; ESP32-S3 is compile-only. |
| Physical watch | Display, sensors, real accounts, phone pairing, microphone and battery life await field acceptance. |

[Actions](https://github.com/QiGai77/RiOSWatch/actions) · [Field acceptance plan](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [Hardware status](hardware/README.md)

---

[MIT License](LICENSE) · [Google Sans OFL](software/assets/GoogleSans-OFL.txt) · [Artwork credits](software/docs/ARTWORK-CREDITS.md)

Thanks to [LVGL](https://github.com/lvgl/lvgl), [Oriole](https://github.com/el/oriole), and [Pi](https://github.com/earendil-works/pi).