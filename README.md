<h1 align="center">RiOS Watch</h1>

<p align="center"><strong>一块能替你做事的手表。</strong><br>在手腕上交代任务，在自己的可信电脑上执行。</p>

<p align="center">
  <a href="software/VERSION"><img src="https://img.shields.io/badge/version-0.1.0-25262b?style=flat" alt="Version 0.1.0"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg" alt="Host regression"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-25262b?style=flat" alt="MIT License"></a>
</p>

<p align="center">
  <a href="README.en.md">English</a> ·
  <a href="software/README.md">快速上手</a> ·
  <a href="software/docs/launch/film.mp4">产品短片</a> ·
  <a href="software/docs/launch/flow-interaction.mp4">FLOW 整机演示</a> ·
  <a href="hardware/README.md">硬件设计</a>
</p>

<p align="center">
  <a href="software/docs/launch/film.mp4"><img src="software/docs/launch/preview.gif" width="100%" alt="RiOS Watch 原版原生交互实录"></a>
</p>

RiOS 是一个面向个人 Agent 的圆屏手表系统。按住表冠与 RIO 对话，授权的私人网关负责模型推理和执行；回复、任务进度、审批与文件结果回到手腕。即使离开电脑，工作也能继续。

> **当前为开发原型。** 腕端软件可在主机运行，ESP32-S3 通过目标编译验证。动图是先前原生软件实录，非实体手表拍摄；自制 PCB 和物理外设仍待验收。

## What's new

新版以 466 × 466 原生 LVGL 圆屏为核心：

- **统一视觉。** Google Sans、RIO 表情、流动表圈、原生控件与开机引导。
- **智能灵动岛。** 并行任务、审批、完成与失败收在可展开的状态卡内；音乐、计时、通知和通话可进入同一套交互。
- **持续工作的 Agent。** 独立会话、模型路由、并发计划、精确审批、取消与重连恢复。
- **80 个原生界面状态。** 覆盖核心体验、Agent 设置、应用与个性化；示例数据与实际网关集成测试分开。

## 功能

| | |
| :--- | :--- |
| **Personal Agent** | 语音或文字对话，Pi Durable、可选 OpenAI 兼容模型、会话历史与个性化。 |
| **Tasks & Island** | 并行任务、实时进度、审批、停止、重试与结果附件。 |
| **Memory & Automations** | 私有记忆、定时提醒、安静时段、Hooks 与任务通知。 |
| **RiOS Connect** | 授权工作区任务和文件、Android 伴侣连接、通知与媒体控制协议。 |
| **Connectors & Skills** | GitHub、Gmail、Calendar、Drive 只读查询；本地 MCP 和 Skills。 |
| **Files** | PDF、Word、PPT、Excel、文本、代码及图片预览，分页、缩放和 SHA-256 校验。 |
| **Everyday Watch** | 28 个应用入口，包括时间、天气、日程、计时、音乐、计算器、手电筒和电量等。 |
| **Wellness & Mini Apps** | 运动、GPS 与健康数据接口；签名小应用审阅、安装和本地存储。 |

[原版交互图库](images/README.md) · [日常应用](software/docs/DAILY_APPS.md) · [文件预览](software/services/document_preview/README.md) · [Mini Apps SDK](software/sdk/miniapps/README.md)

## 架构

```text
RiOS Watch                 Private gateway                     Authorized devices
LVGL · ESP32-S3  <------>  Session · Memory · Pi Durable  <---->  Computer / Android
Touch · Crown              Model routing · Voice · Tools       Local workspace
```

腕端负责即时控制与呈现，重计算和任务执行留在授权主机。模型密钥不写入固件，敏感操作显示精确范围，电脑侧授权独立于手表审批。连接器默认只读；未连接的设备显示实际离线或不可用状态。

[Agent 架构](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [权限与构建配置](software/docs/0.1.0/BUILD-PROFILES.md) · [MCP](software/docs/0.1.0/MCP.md) · [Skills](software/docs/0.1.0/SKILLS.md) · [Automations](software/docs/0.1.0/AUTOMATIONS.md)

## 快速上手

Linux / WSL 下安装 CMake、C/C++ 编译器和 Make，构建原生腕端主机预览。首次构建下载固定版本 LVGL；离线预览不需要模型 API Key。

```bash
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --output "$RIO_BUILD_DIR/offline.png"
```

[软件开发文档](software/README.md) · [网关配置](software/gateway/README.md) · [本地语音](software/gateway/LOCAL_VOICE.md) · [硬件工程](hardware/README.md)

## 项目结构

```text
software/
  device/rtos/   ESP32-S3 / FreeRTOS 固件
  src/           LVGL 腕端界面与应用
  gateway/       私有 Agent 网关、记忆和审批
  companion/     电脑与 Android 伴侣协议
  services/      文档预览及手表服务
  sdk/           Mini Apps
hardware/        KiCad、BOM 与硬件审查
images/          历史原生交互图库
```

## 验证与状态

| 范围 | 当前状态 |
| :--- | :--- |
| 80 个原生界面 | LVGL 渲染测试通过；设计状态使用固定示例数据。 |
| 本地网关集成 | 实际审批、任务停止、附件、计划提醒与重启恢复测试通过。 |
| 主机回归 / ESP32-S3 | 软件提交的 GitHub Actions 通过；ESP32-S3 是 compile-only。 |
| 实体手表 | 屏幕、传感器、真实账户、实际手机配对、麦克风与续航尚待验收。 |

[Actions](https://github.com/QiGai77/RiOSWatch/actions) · [实机验收计划](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [硬件状态](hardware/README.md)

---

[MIT License](LICENSE) · [Google Sans OFL](software/assets/GoogleSans-OFL.txt) · [素材与署名](software/docs/ARTWORK-CREDITS.md)

Thanks to [LVGL](https://github.com/lvgl/lvgl), [Oriole](https://github.com/el/oriole), and [Pi](https://github.com/earendil-works/pi).