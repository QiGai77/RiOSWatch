<p align="center"><a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><img width="100%" src="software/docs/launch/showcase/hero.jpg" alt="RiOS Watch · Your AI agent. On your wrist."></a></p>

<h3 align="center">Your AI agent. On your wrist.</h3>

<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><b>▶ Watch the film 0:54</b></a> &nbsp;·&nbsp;
  <a href="software/README.en.md">Get started</a> &nbsp;·&nbsp;
  <a href="hardware/README.md">Hardware</a> &nbsp;·&nbsp;
  <a href="README.md">简体中文</a>
</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/voice.jpg" alt="Just say it"></p>
<p align="center">Hold the crown and talk. RIO turns what you say into work for your authorized computer and private gateway,<br>then brings results, reminders and replies back to your wrist.</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/progress.jpg" alt="Progress, live"></p>
<p align="center">The Smart Island keeps running tasks, approvals, music and timers in one place. Tap to see progress and files, or stop a task.<br>Pi Durable keeps sessions, parallel tasks and reconnects alive on the host.</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/approval.jpg" alt="Your yes. Every step."></p>
<p align="center">Every action shows its command and scope, then waits for you. Approve, reject and stop each have their own state;<br>sensitive actions also need consent on the host, and attachments are SHA-256 verified.</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/models.jpg" alt="Every model. One turn."></p>
<p align="center">Turn the crown to switch models and bring your own OpenAI-compatible service.<br>Providers like DeepSeek, voice and execution live on your private gateway. No keys in firmware.</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/privacy.jpg" alt="Private by design."></p>
<p align="center">Preferences, history and plans stay on your own gateway, where you can view, edit or forget them.<br>Reminders, MCP, Skills and read-only connectors extend RIO only as far as you allow.</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/apps.jpg" alt="A watch, too."></p>

<div align="center">

| Wrist | Agent |
| :-- | :-- |
| 466 × 466 round AMOLED · ESP32-S3 | Pi Durable · private gateway · parallel tasks |
| Native LVGL · Smart Island · 28 apps | Step-by-step approval · stop · reconnect |
| Alarm, timer, calendar, weather, music, calculator | Local memory, reminders, Skills, MCP |
| Workout, health and sensor APIs | File preview, scoped workspace, Android companion |

</div>

## Build RiOS

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

The Linux / WSL host preview needs no model keys.

[Software](software/README.en.md) · [Agent architecture](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [Gateway](software/gateway/README.md) · [Local voice](software/gateway/LOCAL_VOICE.md) · [Hardware](hardware/README.md)

<details>
<summary><b>Status</b></summary>
<br>

RiOS Watch now targets the **Waveshare ESP32-S3-Touch-AMOLED-1.43C** (466×466 CO5300 AMOLED · CST820 · ES8311/ES7210 · 8 MiB Flash / 8 MiB PSRAM) as its canonical hardware platform. The film and white product images are design concepts; the watch faces are real native LVGL renders, and some screens use sample data.

- Done: local gateway, approvals, stop, attachments and restart recovery integration tests; host regression; Waveshare 1.43C BSP drivers (CO5300 QSPI+TE / CST820 / ES8311+ES7210 / battery & SNTP), HTTP/1.1 TLS Keep-Alive reuse, non-destructive screen-off power saving, Tailscale CGNAT (`100.64.0.0/10`) gateway bind support, and [Blender 4.5 3D-printable watch cradle STL & renders](hardware/README.md).
- Pending physical verification: flashing and bring-up on Waveshare 1.43C hardware, measured audio AEC and battery life, phone pairing and field testing.

[GitHub Actions](https://github.com/QiGai77/RiOSWatch/actions) · [Field acceptance plan](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [Early native recording](software/docs/launch/film.mp4) · [FLOW concept](software/docs/launch/flow-interaction.mp4)

</details>

<br>

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-1d1d1f?style=flat-square" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-1d1d1f?style=flat-square" alt="MIT License"></a>
</p>

<p align="center"><sub><a href="software/assets/GoogleSans-OFL.txt">Google Sans OFL</a> · <a href="software/docs/ARTWORK-CREDITS.md">Artwork credits</a> · Powered by <a href="https://github.com/lvgl/lvgl">LVGL</a> and <a href="https://github.com/earendil-works/pi">Pi</a></sub></p>
