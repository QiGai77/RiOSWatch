<p align="center"><a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><img width="100%" src="software/docs/launch/showcase/hero.jpg" alt="RiOS Watch · Your AI agent. On your wrist."></a></p>

<h3 align="center">把 AI Agent 戴在手腕上。</h3>

<p align="center">
  <b>硬件选用微雪 Waveshare ESP32-S3-Touch-LCD-1.46，配备 1.46 英寸、412 × 412 IPS 触控屏。RiOS 腕端固件、交互和应用均以这块开发板为适配目标。</b>
</p>
<p align="center">触控、BOOT 按键或屏幕麦克风都能发起任务。灵动岛集中显示实时进度、逐步审批、音乐和计时，也能停止任务、预览结果附件并核对 SHA-256。</p>
<p align="center">私人网关通过 Pi Durable 管理持久会话、并行任务和断线恢复，并可接入自选模型、本地语音、提醒、文件预览、Skills、MCP 与只读连接器。</p>
<p align="center">腕端提供 22 个原生 LVGL 应用，包含时钟、闹钟、计时、日历、天气、计算器和 QMI8658 水平仪。有效 RTC 可帮助离线恢复时间，闹钟与计时器可使用板载扬声器提示；闲置息屏后支持触控、按键和摇动唤醒。TF 卡中有兼容 WAV 且扬声器可用时，才显示本地音乐入口。</p>

<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><b>▶ 观看发布片 0:54</b></a> &nbsp;·&nbsp;
  <a href="software/README.md">快速上手</a> &nbsp;·&nbsp;
  <a href="software/device/boards/waveshare_146/README.md">硬件</a> &nbsp;·&nbsp;
  <a href="README.en.md">English</a>
</p>


<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/voice.jpg" alt="Just say it"></p>
<p align="center">按住 BOOT 键或屏幕麦克风说话。RIO 把你的话变成任务，交给你授权的电脑和私人网关去完成，<br>结果、提醒和回复再回到手腕上。</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/progress.jpg" alt="Progress, live"></p>
<p align="center">灵动岛把运行中的任务、审批、音乐和计时收在一处。轻点展开看进度和文件，也能随时停止。<br>Pi Durable 在主机上维持独立会话、并行任务与断线恢复。</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/approval.jpg" alt="Your yes. Every step."></p>
<p align="center">每个动作都先写明命令和影响范围，等你点头。批准、拒绝、停止各有独立状态，<br>敏感操作还需本机确认，结果附件附 SHA-256 校验。</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/models.jpg" alt="Every model. One turn."></p>
<p align="center">点按切换模型，接入你自己的 OpenAI 兼容推理服务。<br>DeepSeek 等提供方、语音和执行都由私人网关管理，密钥不进固件。</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/privacy.jpg" alt="Private by design."></p>
<p align="center">偏好、历史和计划存在你自己的网关里，可以查看、修改、一键遗忘。<br>提醒、MCP、Skills 和只读连接器都按授权扩展 RIO 的能力。</p>

<br>

<p align="center"><img width="100%" src="software/docs/launch/showcase/apps.jpg" alt="A watch, too."></p>

<div align="center">

| 手腕 | Agent |
| :-- | :-- |
| 412 × 412 圆形 IPS · 微雪 ESP32-S3 | Pi Durable · 私人网关 · 并行任务 |
| 原生 LVGL · 灵动岛 · 22 个应用 | 逐步审批 · 停止 · 断线恢复 |
| 闹钟、计时、日历、天气、音乐、计算器 | 本地记忆、提醒、Skills、MCP |
| 触控、BOOT、六轴传感器 | 文件预览、授权工作区、Android 伴侣 |

</div>

## 开始构建

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --waveshare --output "$RIO_BUILD_DIR/offline.png"
```

Linux / WSL 主机预览不需要模型密钥。

[软件](software/README.md) · [Agent 架构](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [网关](software/gateway/README.md) · [本地语音](software/gateway/LOCAL_VOICE.md) · [硬件](software/device/boards/waveshare_146/README.md)

<details>
<summary><b>开发状态</b></summary>
<br>

RiOS Watch 目前是开发原型。宣传片和白底产品图是外观概念示意，表盘画面来自原生 LVGL 实际渲染，并非实物拍摄；部分界面使用示例数据。

- 已通过：本地网关、任务审批、停止、附件、重启恢复的集成测试；主机回归与 ESP32-S3 目标编译。
- 待验证：真实模型账户、传感器、实体手表、手机配对、续航与开发板实测。

[GitHub Actions](https://github.com/QiGai77/RiOSWatch/actions) · [实机验收计划](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [早期原生实录](software/docs/launch/film.mp4) · [FLOW 整机概念](software/docs/launch/flow-interaction.mp4)

</details>

<br>

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-1d1d1f?style=flat-square" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-1d1d1f?style=flat-square" alt="MIT License"></a>
</p>

<p align="center"><sub><a href="software/assets/GoogleSans-OFL.txt">Google Sans OFL</a> · <a href="software/docs/ARTWORK-CREDITS.md">素材与署名</a> · Powered by <a href="https://github.com/lvgl/lvgl">LVGL</a> and <a href="https://github.com/earendil-works/pi">Pi</a></sub></p>
