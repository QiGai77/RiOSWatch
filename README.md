<p align="center"><a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><img width="100%" src="software/docs/launch/showcase/hero.jpg" alt="RiOS Watch · Your AI agent. On your wrist."></a></p>

<h3 align="center">把 AI Agent 戴在手腕上。</h3>

<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><b>▶ 观看发布片 0:54</b></a> &nbsp;·&nbsp;
  <a href="#新手上手">快速上手</a> &nbsp;·&nbsp;
  <a href="software/docs/GETTING-STARTED-WAVESHARE.md">新手手册</a> &nbsp;·&nbsp;
  <a href="software/device/boards/waveshare_146/README.md">硬件</a> &nbsp;·&nbsp;
  <a href="README.en.md">English</a>
</p>
> **新方向：** RiOS 专注 Agent 架构与原生手表软件，硬件采用微雪 ESP32-S3-Touch-LCD-1.46（412 × 412 IPS）。停止自研 PCB，历史设计保留在 Git 记录中。实机验证待完成。[开发板与构建指南](software/device/boards/waveshare_146/README.md)。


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

## 新手上手

购买 **[微雪 ESP32-S3-Touch-LCD-1.46 整板](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46)**，不是裸屏。它已集成 ESP32-S3、16 MB Flash / 8 MB PSRAM、412 × 412 圆屏、触控、Wi-Fi、麦克风、音频、六轴传感器、RTC、TF 和 USB-C。首次用 USB 供电，不需要自己画 PCB 或焊接。

| 第一步 | 接下来怎么做 |
| :-- | :-- |
| 还没买板 | 在 Linux / WSL 编译并查看实际 412 × 412 LVGL 渲染，不需要模型账号 |
| 已收到板子 | 用 USB 测出厂屏幕和触控，记录 COM 串口并完整备份 16 MB Flash |
| 编译 RiOS | Arduino CLI 1.6.1 + ESP32 Core 3.3.11，使用唯一微雪目标及固定 LVGL |
| 准备 Agent | 在自己的电脑启动私人网关，配置 Pi + DeepSeek 或可选 Codex，准备本地语音 |
| 准备连网 | 配置自己的 2.4 GHz Wi-Fi、可信 HTTPS、私人 NVS；模型密钥不进入表 |
| 正式烧录、佩戴 | 等待经真实板验证的镜像和完整烧录清单，再执行刷机、自检及功能验收 |

> **注意：目前是开发原型，不是开箱即用的已发布固件。** CI 的 ESP32-S3 编译产物标记为 compile-only / flashable: false，请勿直接烧录或覆盖出厂 Flash。PR #4、PR #5 的修复仍是草稿分支，合并后需要重新验收。

**[打开完整中文入门手册 →](software/docs/GETTING-STARTED-WAVESHARE.md)**

手册包含 Windows 备份、WSL 构建、未来正式刷机流程、HTTPS 与 Wi-Fi 配置、首个真实 Agent 任务、22 个原生应用及条件本地音乐入口、故障恢复和实物验收清单。保留 [官方出厂恢复方法](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46/Firmware-Flashing)。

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
