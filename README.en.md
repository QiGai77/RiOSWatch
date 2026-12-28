<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><img width="100%" src="software/docs/launch/showcase/hero.jpg" alt="RiOS Watch — Your AI agent. On your wrist."></a>
</p>

<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><strong>Watch the launch film · 0:54</strong></a> ·
  <a href="README.md">简体中文</a> ·
  <a href="software/README.en.md">Get started</a> ·
  <a href="hardware/README.md">Hardware</a>
</p>

---

<p align="center"><img width="100%" src="software/docs/launch/showcase/voice.jpg" alt="Just say it. Voice interaction"></p>

Hold the crown to speak or type. Your authorized computer and private gateway handle the work; conversations, reminders and results arrive on your watch. No need to stay at your desk.

<p align="center"><img width="100%" src="software/docs/launch/showcase/progress.jpg" alt="Progress, live. Smart Island task progress"></p>

Smart Island brings active tasks, approvals, music, timers and notifications into one place. Tap to expand, inspect progress and files, or stop a task. Pi Durable handles independent sessions, parallel tasks and reconnect recovery on the host.

<p align="center"><img width="100%" src="software/docs/launch/showcase/approval.jpg" alt="Your yes. Every step. Scoped approval"></p>

Review the exact action and scope before approving or rejecting it. Sensitive computer actions need independent host consent, and result attachments are SHA-256 verified. Access to tools never implies unlimited permissions.

<p align="center"><img width="100%" src="software/docs/launch/showcase/models.jpg" alt="Every model. One turn. Model selection"></p>

Choose model and persona settings on the watch and connect your own OpenAI-compatible inference service. DeepSeek and other configured providers stay on the private gateway, alongside voice and agent execution.

<p align="center"><img width="100%" src="software/docs/launch/showcase/privacy.jpg" alt="Private by design. Personal memory"></p>

Preferences, history and plans stay on your own gateway, where they can be viewed, edited and deleted. Scheduled reminders, local MCP, Skills and authorized read-only connectors extend RIO. Model keys stay off the firmware.

## A watch, and more.
A round display, a crown, native LVGL and Google Sans. RiOS is more than an agent interface, with familiar everyday watch experiences.

| **Wrist OS** | **Agent OS** |
| :--- | :--- |
| 466 × 466 round AMOLED · ESP32-S3 | Pi Durable · Private gateway · Parallel tasks |
| Smart Island · 28 app entry points | Scoped approvals · Stop · Reconnect recovery |
| Alarms, timers, calendar, weather, music, calculator | Memory, reminders, Skills, MCP |
| Fitness, health and sensor interfaces | File previews, workspace authorization, Android companion |

## Build RiOS

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

The Linux / WSL native host preview runs without a model key. See documentation for firmware, voice, gateway and application development.

[Software](software/README.en.md) · [Agent architecture](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [Gateway](software/gateway/README.md) · [Local voice](software/gateway/LOCAL_VOICE.md) · [Hardware](hardware/README.md)

<details>
<summary>Development and verification status</summary>

RiOS is a development prototype. The launch film and white product illustrations present a concept enclosure; the watch-face images are actual native LVGL software renders, not physical-watch footage. All 80 native design states rendered in LVGL, using fixtures where needed. Local gateway integration, approvals, cancellation, attachments and restart recovery passed. Host regression and ESP32-S3 compile-only checks passed. Physical displays, real provider accounts, sensors, phone pairing, microphone, battery life and production PCB acceptance remain unverified.

[GitHub Actions](https://github.com/QiGai77/RiOSWatch/actions) · [Field acceptance](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [Earlier native recording](software/docs/launch/film.mp4) · [FLOW enclosure concept](software/docs/launch/flow-interaction.mp4)

</details>

---

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-25262b?style=flat" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-25262b?style=flat" alt="MIT License"></a>
</p>

<p align="center"><a href="software/assets/GoogleSans-OFL.txt">Google Sans OFL</a> · <a href="software/docs/ARTWORK-CREDITS.md">Artwork credits</a> · Powered by <a href="https://github.com/lvgl/lvgl">LVGL</a> and <a href="https://github.com/earendil-works/pi">Pi</a></p>