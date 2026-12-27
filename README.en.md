<p align="center">
  <a href="software/docs/launch/flow-interaction.mp4"><img width="100%" src="software/docs/launch/flow-poster.png" alt="Meet RIO. FLOW enclosure concept with the actual native watch interface"></a>
</p>

<h1 align="center">RiOS Watch</h1>
<p align="center"><a href="images/README.md">Full interaction gallery · 147 native UI screens</a></p>


<p align="center"><strong>A watch that does the work.</strong></p>
<p align="center">Give RIO a task on your wrist. Run it on your own computer.</p>

<p align="center">
  <a href="README.md">简体中文</a> ·
  <a href="software/README.en.md">Get started</a> ·
  <a href="software/docs/launch/flow-interaction.mp4"><strong>Watch the FLOW demo · 0:59</strong></a> ·
  <a href="software/docs/launch/film.mp4">Original product film · 1:17</a> ·
  <a href="hardware/README.md">Hardware</a>
</p>

> **Development status: runnable host prototype · ESP32-S3 compile-only evidence · custom PCB on production hold.** FLOW is a Blender enclosure concept with captured native LVGL host footage, not a physical watch. [Field acceptance plan](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [Hardware status](hardware/README.md)

**Public release v0.1.0.** This repository contains the complete release source and hardware snapshot. Earlier development commits, CI runs and archived media remain in the private development repository, so historical links may require access. See [Actions](https://github.com/QiGai77/RiOSWatch/actions) for public verification.

## Meet RIO

RiOS is a personal-agent system designed for a round watch screen. Hold the crown to give it a task. Your authorized computer or private gateway does the work. Progress and results arrive on the watch, with your approval where needed.

<p align="center">
  <a href="software/docs/launch/film.mp4"><img width="100%" src="software/docs/launch/preview.gif" alt="Recorded interactions from RiOS native software"></a>
</p>

## Core features

These product images use actual running LVGL screens inside an illustrative enclosure. Phone, connector and sensor validation limits are stated in the relevant sections.

### 01 · Personal Agent

<img src="software/docs/launch/features/agent.jpg" width="100%" alt="RIO home, voice-control state and actual local Pi SDK conversation">

**An agent that can keep working.** RiOS opens directly into RIO rather than an app grid. Hold the crown to speak or enter text, and return to other apps while work continues.

- **Pi Durable 1.12.0:** durable conversations, typed tool proposals and stepwise approval on a trusted host.
- **Models:** DeepSeek by default; optional owner-authorized Codex login. Model credentials stay off the watch.
- **Voice:** optional resident faster-whisper / Piper, prewarming, captions, speech and interruption on separate workers.
- **Responsiveness:** local deterministic controls take priority; heavy inference and work run on the host. Historical controlled host measurements reduced task-control input from 535 to 5 ms and median second Pi approval display from 78.6 to 28.1 ms, not measured wearable network latency.

[Agent architecture](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [Local voice](software/gateway/LOCAL_VOICE.md) · [Latency tests](software/docs/0.1.0/WATCH-LATENCY.md)

<p align="center">
  <img width="100%" src="software/docs/launch/chat.gif" alt="RIO in black and white with expandable progress, model setup and personalization">
</p>

Two native LVGL host captures play side by side. A [local test endpoint](software/tests/watch_profile_native.py) supplies a fixed reply; no live code review took place. The updated native interface uses **Roboto**. Existing animated previews retain their captured appearance.

#### Chat and personalization

Is the build still running? Tap **Catch me up** for active tasks, your next reminder and unread count. The private gateway assembles the brief without calling a model.

| To do this | On the watch |
| --- | --- |
| Check progress | Expand **Reviewing Code...** to see whether the request was sent and is awaiting a reply. Tap again to collapse or × to stop waiting. |
| Switch models | Tap the model name, enter a base URL, model ID and optional API key, then tap **Save & connect**. The dot beside RIO shows connection status. |
| Personalize RIO | Tap **···** to choose from four personas, four tones and two voices, stella and tide. Voice applies across the gateway and depends on the speech backend. |
| Set the colors | Pick black or white in Settings, then choose one of six button accents. Your selection survives a restart. |

<details>
<summary>Connect an OpenAI-compatible inference service</summary>

Enter an HTTPS base URL such as `https://example.org/v1`. The gateway appends `/chat/completions` or accepts the complete endpoint. HTTP is available on gateway loopback. Saving sends a short test request before switching models.

The key stays in memory for the session. Switching models clears the conversation’s model context. Clear all three fields and save to restore the default provider. Custom models handle text chat. Computer tools remain under the trusted task workflow.

</details>

### 02 · Tasks

<img src="software/docs/launch/features/tasks.jpg" width="100%" alt="Actual approval, two parallel local compilation jobs and verified completed output">

**Work continues away from your desk.** Delegate builds and project checks to authorized workspaces. The images show two real local jobs compiling six RiOS source modules, not simulated progress.

- **Real builds:** configure a named owner-local build profile, e.g. `build app/debug`. Pi proposes the exact project, workspace and fixed arguments. The paired computer independently confirms execution. Builds cannot enter the read-only auto-approval list. [Build profiles](software/docs/0.1.0/BUILD-PROFILES.md)
- Independent task cards, type icons, animated progress, completion status, screenshots and attachment entry points.
- Exact-scope approval, rejection and cancellation. The current Pi workflow supports up to two independently approved steps.
- Real process output, logs, screenshots and attachments with SHA-256 file verification.
- Stop eligible local processes and retain completed results. Failed tasks enter visible terminal states; retries require fresh approval.

<img src="software/docs/launch/task-flow.svg" width="100%" alt="Request, approval, trusted host execution and delivery">

[Multi-step verification](software/docs/0.1.0/MULTISTEP.md) · [Task UI](software/docs/TASK-VIEW.md)

### 03 · Personal Memory & Reminders

<img src="software/docs/launch/features/memory.jpg" width="100%" alt="Actual local memory retrieval, scheduled reminder and task completion notifications">

**Remember what matters and bring it back when needed.** Preferences, project notes and ongoing matters live in your private gateway.

- Search, edit and delete local memory with revision-guarded writes and deletion.
- Scheduled reminders, task completion and failure notifications.
- **Automations & Hooks:** owner-configured recurring reminders, fixed local-file hash checks, and task-terminal notifications. Rules persist on the gateway; the watch shows the next due time. [Rule configuration](software/docs/0.1.0/AUTOMATIONS.md)
- Phone notification filtering by permitted apps and keywords, plus quiet hours.
- Private contents are not automatically shared with a model; sharing requires explicit consent.

[Memory, reminders and notifications](software/docs/personal/README.md)

### 04 · RiOS Connect

<img src="software/docs/launch/features/connect.jpg" width="100%" alt="Real stopped local computer task, filtered notice, and simulated phone call controls">

**Make your computer a portable workspace.** The companion service performs bounded operations; RiOS handles requests, progress and results.

| Computer | Android companion |
| :--- | :--- |
| Scoped terminal, directories and project files | Explicit pairing and filtered notifications |
| Process output, exit state and targeted stop | Call status and answer/hang-up protocol |
| File operations, screenshots and revocable pairing | Media state/control and restricted device operations |

Independent local permissions and confirmations apply. Local process and protocol fixtures are verified; full desktop visual operation, real phone pairing and physical calls still require acceptance.

[Workspace and device connection](software/companion/connect/README.md) · [Android companion](software/companion/android/)

### 05 · Connectors

<img src="software/docs/launch/features/connectors.svg" width="100%" alt="Nine supported read-only actions across GitHub, Gmail, Google Calendar and Google Drive">

RIO can propose scoped queries to services you authorize. The gateway performs the read after approval and returns the result, without automatic service writes or private-content sharing with the model.

| Service | Available query |
| :--- | :--- |
| GitHub | Repository metadata/search, issues and issue search |
| Gmail | Search, specific message headers and text body |
| Google Calendar | Primary calendar events over the next 30 days |
| Google Drive | File listing and metadata |

All nine read-only actions have local verification. Actual accounts and OAuth require owner setup. The illustration above describes capabilities, not a signed-in account.

Native Connectors shows local configuration and authorization status for these services and MCP without polling external accounts.

- **MCP:** explicitly approved calls to owner-configured, preinstalled local stdio tools. No model-selected installation, executable or URL. [Integration](software/docs/0.1.0/MCP.md)
- **Skills:** browse available owner-local skills and explicitly select instructions for the Agent. Embedded scripts are not executed automatically. [Usage](software/docs/0.1.0/SKILLS.md)

[Connector authorization and capabilities](software/gateway/connectors/README.md)

### 06 · Files

<img src="software/docs/launch/features/files.jpg" width="100%" alt="Real compilation log attachment, screenshot view and a host-rendered spreadsheet example">

**Results are more than a chat message.** Browse files, logs, screenshots and reports returned by tasks.

- PDF, Word, PowerPoint, Excel, plain text, code and PNG/JPEG/WebP image preview.
- Trusted-host document conversion for full-screen pages and zoom on the watch, without running Office on ESP32.
- Permission-scoped file access, independent output integrity checks, and no automatic model exposure.

The right image is an actual sample generated by the host preview service, not a physical watch capture.

[Files and preview service](software/services/document_preview/README.md)

### 07 · Everyday Watch

<img src="software/docs/launch/features/everyday.jpg" width="100%" alt="Native timer, media-control interface, and quick controls">

Hold the screen for Applications. Navigate with the crown; + / − continue or stop AI actions and control ordinary apps in other modes.

| Category | Apps |
| :--- | :--- |
| Time and plans | Clock, Calendar, Weather, Alarm, Timer, Stopwatch, World clock |
| Media and phone | Music, On-watch audio, Notifications, Phone, Camera remote entry |
| Utilities | Calculator, Flashlight, Level, Noise, Battery, Quick controls, Settings, About |
| Other | Files, Workout, Health, Health history, Mini apps |

28 native app entries, including Connectors, Skills and Automations. Real local WAV decoding and basic utilities have been verified in software; phone media, live weather and physical outputs depend on configuration and hardware.

### 08 · Wellness & Mini Apps

<img src="software/docs/launch/features/wellness.jpg" width="100%" alt="Native workout, health page with no connected sensors, and verified signed mini-app install">

Exercise supports indoor timing and GPS route inputs with distance and pace. Health has heart-rate, SpO2 and step interfaces plus history; missing data stays blank. Physical sensors, medical accuracy and real wearable testing remain outstanding.

Declarative mini-apps support signature verification, permission review, installation and local state. A signed mini-app installation and persisted counter were tested without granting arbitrary script execution.

[Fitness and health](software/docs/FITNESS_V3.md) · [Mini Apps SDK](software/sdk/miniapps/README.md) · [Daily apps](software/docs/DAILY_APPS.md)

## Architecture

<img src="software/docs/launch/architecture.svg" width="100%" alt="RiOS watch, private gateway, Pi Agent, personal memory, local voice, models and connected devices">

The watch handles immediate interaction, while Pi and heavy computation remain on a trusted host. Secrets remain off-device, material actions require independent approval, and connectors are read-only.

<br>

## Develop and build

### Try the host prototype first

On Linux / WSL with CMake, Make and a C/C++ compiler, build the pinned native LVGL host and capture the default UI without an API key. The first build downloads the pinned LVGL source; duration depends on the toolchain and network. This is a **host preview**, not flashable firmware.

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

`ESP32-S3` · `FreeRTOS` · `LVGL` · `Pi Durable` · `DeepSeek` · `Roboto`

| | |
| :--- | :--- |
| [**Getting started**](software/README.en.md) | Local setup, voice, builds and device integration |
| [**Agent architecture**](software/docs/0.1.0/AGENT-ARCHITECTURE.md) | Durable tasks, approvals and the trusted gateway |
| [**Personal memory**](software/docs/personal/README.md) | Memory, reminders and notifications |
| [**Hardware**](hardware/README.md) | Separate KiCad projects, BOM, board previews and engineering review files |

<p align="center">
  <a href="software/VERSION"><img alt="Version 0.1.0" src="https://img.shields.io/badge/version-0.1.0-1a1a1a?style=flat-square"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img alt="Host regression" src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg"></a>
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-1a1a1a?style=flat-square"></a>
</p>

> **Development status:** The film highlights actual local build and approval workflows, personal memory, reminders and native apps. Phone and sensor inputs are simulated. This is not physical watch footage; live speech recognition was not validated in this film. Earlier host regression and ESP32-S3 compile-only evidence are available; the updated UI has not been verified on a physical watch. Physical display, live user accounts, actual phone pairing, battery life and manufacturing still require validation. See [software](software/README.en.md) and [hardware](hardware/README.md).

[MIT License](LICENSE) · [Roboto OFL](software/assets/Roboto-OFL.txt) · Thanks to [Oriole](https://github.com/el/oriole), [LVGL](https://github.com/lvgl/lvgl) and [Pi](https://github.com/earendil-works/pi). [Artwork and credits](software/docs/ARTWORK-CREDITS.md)
