<h1 align="center">RiOS Watch</h1>
<p align="center">你的个人 Agent，随手可及。</p>
<p align="center">
  <a href="https://github.com/QiGai77/RiOSWatch"><img alt="Version 0.2.0" src="https://img.shields.io/badge/version-0.2.0-334155?style=flat-square"></a>
  <img alt="ESP32-S3" src="https://img.shields.io/badge/ESP32--S3-FreeRTOS-475569?style=flat-square">
  <img alt="LVGL 9.4" src="https://img.shields.io/badge/LVGL-9.4-64748b?style=flat-square">
  <img alt="Pi Durable" src="https://img.shields.io/badge/Pi_Durable-1.12.0-64748b?style=flat-square">
  <a href="LICENSE"><img alt="MIT" src="https://img.shields.io/badge/license-MIT-475569?style=flat-square"></a>
</p>
> **新方向：** RiOS 专注 Agent 架构与原生手表软件，硬件采用微雪 ESP32-S3-Touch-LCD-1.46（412 × 412 IPS）。停止自研 PCB，历史设计保留在 Git 记录中。实机验证待完成。[开发板与构建指南](device/boards/waveshare_146/README.md)。

<p align="center"><a href="README.en.md">English</a> · <a href="#快速开始">快速开始</a> · <a href="#系统架构">架构</a> · <a href="#开发状态">开发状态</a></p>

---

RiOS 是一个 **Agent-first 圆屏智能手表软件原型**。用语音交代工作，让授权的电脑或私有网关执行，再在手腕查看审批、进度、截图与文件。手表不是缩小版桌面，不需要把复杂应用搬进 1.46 英寸屏幕。

0.1.0 将真正的 Pi Durable SDK 接入默认 Agent 运行路径；ESP32-S3 上运行 FreeRTOS 与原生 LVGL，保持轻量。重计算和工具调用留在可信主机。

> **开发状态：** 当前主机回归与 ESP32-S3 目标编译（compile-only）均在 CI 中通过；此前版本的真实本地语音有历史实测记录。尚未烧录实体手表、接入真实个人账户或完成硬件认证；不要将 compile-only 镜像烧录到未经适配的板卡。

[产品首页与最新实录影片](../README.md) · [开发文档索引](docs/README.md)

## 核心体验

| 能力 | 当前实现 |
| :--- | :--- |
| **Personal Agent** | 真正的 Pi Durable、独立持久会话、DeepSeek 默认与可选 Codex 登录、连续两步审核与真实文件校验。旧 Agent V2 支持显式记忆、工作流和并发任务。 |
| **快速语音** | 预置 faster-whisper / Piper 可选常驻与预热，短答优先；录音、播报、停止互不阻塞 UI。 |
| **Tasks** | 动态任务状态、逐步审批、任务停止、截图与文件交付；文件结果经过完整性验证。 |
| **Connect** | 授权的 PC 终端、工作区文件读写与限定设备操作；独立配对及本机确认。 |
| **连接器** | GitHub、Gmail、Google Calendar、Google Drive，九类受控只读动作，真实账号需本人授权。 |
| **Files** | PDF、Word、PPT、Excel、纯文本、代码、图片预览，资源管理与全屏分页缩放。 |
| **基础手表** | 时钟、闹钟、计时、日历、天气、音乐、通知；Android 配对和心率/GPS/运动接口，实物待验收。 |

首页以 AI 为主，触控进入 Agent、日常、互联、工具四组共 22 个应用。短按 BOOT 返回首页，长按 BOOT 对话，也可以在屏幕上操作。没有实体表冠、加减键、心率与 GPS；不显示未接入的本地音乐和小程序入口。电池只显示 ADC 电压。

### 0.1.0 · 更快、更轻

| 路径 | 优化前 | 优化后 |
| :--- | ---: | ---: |
| 任务控制输入（FreeRTOS host，mock HTTPS） | 535 ms | **5 ms** |
| 第一步批准至第二步新审批（真实 SDK、本地文件，P50） | 78.6 ms | **28.1 ms** |
| 中文语音识别（实际 CPU Small，HTTP，P50） | 5.80 s | **2.74 s** |
| 中文语音合成（实际本地 Piper，P50） | 1.45 s | **0.44 s** |

<sub>测试使用同一云端 host、受控模型与合成中文语音；实际网络、实体表、商业模型和噪声环境没有测量。语音预热约 3.02 s，在启动时独立完成。详见 [腕上响应测试](docs/0.1.0/WATCH-LATENCY.md) 与 [本地语音测试](docs/0.1.0/VOICE-LATENCY.md)。</sub>

实际 native 截图与严格验收可见 [Pi 多步骤测试](docs/0.1.0/MULTISTEP.md)。

## 系统架构

[维护者：当前源码目录、状态所有权、协议与构建验收规则](docs/ARCHITECTURE.md)。


```mermaid
flowchart TD
    W["RiOS Watch<br/>ESP32-S3 · FreeRTOS · LVGL"] <-->|"已认证 HTTPS · 音频 / 状态 / 文件"| G["私有 Gateway<br/>会话 · 权限 · 任务 · 结果校验"]
    G <-->|"本机进程 IPC"| P["Pi Durable<br/>对话 · 工具提案"]
    G <-->|"本地常驻进程"| V["Whisper / Piper"]
    P --> M["DeepSeek / 可选 Codex"]
    G <-->|"逐步审核"| C["Connect<br/>电脑 / Android"]
    G --> A["只读连接器 · 本地文件服务"]
```

- Pi SDK 运行在用户授权 PC 或私有网关上，不在 ESP32 上运行 Node。
- Pi 目前两步工作流支持明确命名的文件 SHA-256、工作区列表及只读连接器；每一步独立审批。现有 Agent V2 / Connect 的受限工作流继续保留。
- API key / OAuth 凭据不进入手表或模型工具上下文；原始私有文件与连接器正文不因审批操作而自动传给模型。
- UI、语音、网络与传感器使用独立运行任务。快速唤醒、忙闲自适应刷新和有界 IPC 降低不必要等待。

### 仓库结构

| 目录 | 职责 |
| :--- | :--- |
| `src/` & `include/` | 原生 LVGL 腕端核心，按 `app/events`、`app/remote`、`app/views`、`apps/` 分层；共享 `/v1/*` 路由契约在 `include/rio_gateway_routes.h` |
| `device/` & `native/` | 微雪 `waveshare_146` BSP、FreeRTOS 运行时与桌面 Host 适配（`rio_gateway_http`/`snapshot`/`watch`） |
| `gateway/` | 模块化 Python 私人网关（`http_server`、`providers`、`approval_fsm`、`tool_executor`、`connect_v2`、`phone_link`、`pi_agent/`） |
| `services/` & `companion/` | 手表服务与文档预览（`services/`）、PC Connect 与 Android 伴侣（`companion/`） |
| `simulator/` & `tests/` | 浏览器模拟器（`simulator/web/`）、产品级回归与架构边界测试（`tests/`） |
| `cmake/` & `scripts/` | 模块化构建配置与 CI 校验脚本 |

[Agent 架构](docs/0.1.0/AGENT-ARCHITECTURE.md) · [系统架构](docs/ARCHITECTURE.md) · [Pi 运行时](gateway/pi_agent/GATEWAY.md) · [多步骤验收](docs/0.1.0/MULTISTEP.md) · [RTOS](device/rtos/README.md)

## 快速开始

在仓库根目录进入 `software/`（下文所有命令均在此目录执行）。Linux/WSL 或已配置的 Windows 开发环境需要 Python 3.12、Node.js ≥22.19。模型与凭据由本人准备，**不要放进仓库或固件**。

```bash
python3 -m venv build-venv
source build-venv/bin/activate
python -m pip install -r requirements-v3.txt
npm --prefix gateway/pi_agent ci --ignore-scripts

# 通过本机密钥管理器配置 DEEPSEEK_API_KEY。
export RIO_GATEWAY_TOKEN="$(python -c 'import secrets; print(secrets.token_urlsafe(32))')"
python rios.py --workspace "$HOME/RiOS-data" --documents --agent-engine pi
```

默认只监听 localhost。使用 `--agent-engine native` 可显式切换兼容引擎；Codex 订阅由用户通过 [Pi 专属登录](gateway/pi_agent/GATEWAY.md) 授权，不自动使用订阅语音 API。

**低延迟本地语音**：预置本地模型并配置路径，启用 resident：

```bash
export RIO_ASR_PROVIDER=faster-whisper
export RIO_ASR_BIN=/path/to/voice-venv/bin/python
export RIO_ASR_MODEL=/path/to/faster-whisper-small
export RIO_ASR_LANGUAGE=zh
export RIO_ASR_RESIDENT=1

export RIO_TTS_PROVIDER=piper
export RIO_TTS_BIN=/path/to/voice-venv/bin/piper
export RIO_TTS_PYTHON=/path/to/voice-venv/bin/python
export RIO_TTS_MODEL=/path/to/zh_CN-huayan-medium.onnx
export RIO_TTS_RESIDENT=1
export RIO_VOICE_PREWARM=1
```

[语音依赖及 Windows 配置](gateway/LOCAL_VOICE.md) · [电脑 Connect](companion/connect/README.md) · [Android 伴侣](companion/android/) · [连接器授权](gateway/connectors/README.md) · [浏览器模拟器](simulator/web/README.md)

## 构建与验证

Linux/WSL 需要 CMake、GCC/G++、Make、libcurl 和 OpenSSL 开发包；文档转换需 LibreOffice 等本地依赖。

```bash
bash scripts/verify-ci.sh
./build-host/rios_watch --output build-host/offline.png

npm --prefix gateway/pi_agent test
python -m unittest discover -s gateway/connectors/tests -v
bash device/rtos/test-host.sh

export RIO_LVGL_DIR="$(bash scripts/bootstrap_lvgl.sh)"
bash device/rtos/build-rtos.sh . build-rtos
```

此前 0.1.0 的 ESP32-S3 交叉编译（Arduino CLI 1.6.1 / core 3.3.11）：程序 2,855,279 B / 4 MiB，静态 RAM 199,072 B / 320 KiB。属于 **compile-only**，不得凭此宣称板级功能、续航或量产可用。

**最新回归：** [Host regression](https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml) 覆盖 Python 网关/连接器/服务回归、原生 LVGL CTest、Pi SDK、Web fixture、FreeRTOS host 与 ESP32-S3 目标编译（compile-only）。实体手表、真实模型账户与外设功耗仍需真机验收。本轮语音固定样本 10/10 识别正确，随机合成回环有一次误识，准确率仍需真机测试。

[首轮验收记录](docs/0.1.0/VERIFICATION.md) · [目标源码与构建证据](docs/0.1.0/watch-target/target-build-evidence.json) · [本地语音回归](docs/0.1.0/VOICE-LATENCY.md) · [历史 0.0.1 验收](https://github.com/QiGai77/RiOS-Watch/blob/4f7c3475642e7cf2a91645f234428627d5801d98/software/docs/0.0.1/STATUS.md)

## 最新稳定性优化

- 触控读取失败或坐标异常时取消手势，防止误触任务审批及停止。
- Agent 模型响应异常、搜索断流进入终态，保留已完成结果，重试须重新审核。
- 私人记忆使用精确 revision 保护，防止并发覆盖和同名记录误删。
- R30 电源接口与 MAXM86161A 采样、质量门控，默认禁用未验证硬件。
- [微雪开发板适配](device/boards/waveshare_146/README.md) 的 Gerber 仍为 REVIEW-HOLD。

## 开发状态

优先做深 Agent，不盲目增加普通手表应用。

| 优先级 | 下一阶段 |
| :--- | :--- |
| P0 | 更低的语音首字延迟、轻量确定性本地指令、Pi 多步骤与并行调度 |
| P0 | [个人记忆与主动提醒](docs/personal/README.md)：本地 CRUD、精确授权 Pi 查询、计划提醒、安静时段、任务完成/失败主动通知、手机通知本地应用/关键词筛选已接入；腕上记忆管理及更智能的消息相关性判断待完善 |
| P0 | 用户授权应用的视觉操作闭环：PC Computer Use / Skydive 接口与 Android 应用界面、点击、输入、关键截图；独立权限、敏感动作确认、紧急停止 |
| P1 | 实体手表、手机通知配对、真实麦克风扬声器、GPS/心率、功耗和弱网重连 |
| 后续 | Live 相机、实时视觉识别与可打断的语音对话；先验证用户授权的手机相机，再评估手表相机硬件 |
| P2 | 日常基础应用够用即可；复杂支付、应用商店和专业运动分析不是当前重点 |

*已有本地时间提醒、任务结果通知、通知同步协议、统一的显式记忆与计划提醒；自动个性化推理、完整跨设备 Computer Use 仍须进一步实现和真机验收。*

## 许可与致谢

[MIT](LICENSE)。RiOS 的视觉与软件演进源于 [Oriole](https://github.com/el/oriole)，保留 Eliz 及其前身 HaloWatch 的 PopaSpinka 的作者署名。感谢 [LVGL](https://github.com/lvgl/lvgl)、[Pi](https://github.com/earendil-works/pi) 与各开源项目。第三方模型由使用者独立准备，遵守其许可；详见 [素材来源](docs/ARTWORK-CREDITS.md)。

<p align="center"><sub>Built for a small screen. Designed to do real work.</sub></p>

## Native UI audit

[Actual per-screen LVGL tests and before/after captures](docs/ui/README.md).
