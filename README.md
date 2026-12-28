<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><img width="100%" src="software/docs/launch/showcase/hero.jpg" alt="RiOS Watch — Your AI agent. On your wrist."></a>
</p>

<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch/raw/refs/heads/main/software/docs/launch/rioswatch-launch-720p.mp4"><strong>观看发布会宣传片 · 0:54</strong></a> ·
  <a href="README.en.md">English</a> ·
  <a href="software/README.md">快速上手</a> ·
  <a href="hardware/README.md">硬件设计</a>
</p>

---

<p align="center"><img width="100%" src="software/docs/launch/showcase/voice.jpg" alt="Just say it. Voice interaction"></p>

按住表冠，说话或输入文字。RIO 会在你授权的电脑和私人网关上处理任务，手表负责对话、提醒和结果交付。工作不必停留在屏幕前。

<p align="center"><img width="100%" src="software/docs/launch/showcase/progress.jpg" alt="Progress, live. Smart Island task progress"></p>

灵动岛把运行中的任务、审批、音乐、计时和通知放在同一个位置。轻点展开，查看进度、文件和结果，也可以停止任务。Pi Durable 在主机维持独立会话、并行任务与重连恢复。

<p align="center"><img width="100%" src="software/docs/launch/showcase/approval.jpg" alt="Your yes. Every step. Scoped approval"></p>

任务明确显示请求和影响范围；批准、拒绝、停止均有独立状态。敏感电脑操作还需本机确认，结果附件使用 SHA-256 校验。即使模型接入了工具，也不会自动获得额外权限。

<p align="center"><img width="100%" src="software/docs/launch/showcase/models.jpg" alt="Every model. One turn. Model selection"></p>

在腕端选择模型和个性化设置，连接己方 OpenAI 兼容推理服务。支持 DeepSeek 等已配置提供方；语音、模型与执行任务由私人网关管理。

<p align="center"><img width="100%" src="software/docs/launch/showcase/privacy.jpg" alt="Private by design. Personal memory"></p>

偏好、历史和计划存储在自己的网关，支持查看、修改和删除。定时提醒、MCP、Skills，以及经授权的只读连接器扩展 RIO 的能力。密钥不写入固件。

## A watch, and more.
圆屏、表冠、原生 LVGL、Google Sans。RiOS 不只是对话入口，也保留日常手表体验。

| **Wrist OS** | **Agent OS** |
| :--- | :--- |
| 466 × 466 圆形 AMOLED · ESP32-S3 | Pi Durable · 私有网关 · 并行任务 |
| 灵动岛 · 28 个应用入口 | 精确审批 · 取消 · 重连恢复 |
| 闹钟、计时、日历、天气、音乐、计算器 | 本地记忆、提醒、Skills、MCP |
| 运动、健康与传感器数据接口 | 文件预览、授权工作区与 Android 伴侣 |

## Build RiOS

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

Linux / WSL 主机预览无需模型密钥。硬件、语音、网关与应用开发见下列文档。

[软件](software/README.md) · [Agent 架构](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [网关](software/gateway/README.md) · [本地语音](software/gateway/LOCAL_VOICE.md) · [硬件](hardware/README.md)

<details>
<summary>开发状态与验证</summary>

当前为开发原型，宣传片和白底产品图均为外观概念示意，配图中的表盘来自原生 LVGL 实际软件渲染，不是物理实拍。80 个界面状态通过原生 LVGL 渲染，部分使用设计示例数据；本地网关、任务审批、停止、附件和重启恢复通过集成测试。主机回归与 ESP32-S3 目标编译通过。真实模型账户、传感器、物理手表、手机配对、续航及 PCB 生产放行仍待验证。

[GitHub Actions](https://github.com/QiGai77/RiOSWatch/actions) · [实机验收计划](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [早期原生实录](software/docs/launch/film.mp4) · [FLOW 整机概念](software/docs/launch/flow-interaction.mp4)

</details>

---

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-25262b?style=flat" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-25262b?style=flat" alt="MIT License"></a>
</p>

<p align="center"><a href="software/assets/GoogleSans-OFL.txt">Google Sans OFL</a> · <a href="software/docs/ARTWORK-CREDITS.md">素材与署名</a> · Powered by <a href="https://github.com/lvgl/lvgl">LVGL</a> and <a href="https://github.com/earendil-works/pi">Pi</a></p>