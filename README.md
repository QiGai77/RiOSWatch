<p align="center">
  <a href="software/docs/launch/flow-interaction.mp4"><img width="100%" src="software/docs/launch/flow-poster.png" alt="Meet RIO. FLOW 整机概念与实际原生手表界面"></a>
</p>

<h1 align="center">RiOS Watch</h1>
<p align="center"><a href="images/README.md">完整交互图库 · 147 张原生界面</a></p>


<p align="center"><strong>一块能替你做事的手表。</strong></p>
<p align="center">在手腕上交代任务，在自己的电脑上执行。</p>

<p align="center">
  <a href="README.en.md">English</a> ·
  <a href="software/README.md">快速上手</a> ·
  <a href="software/docs/launch/flow-interaction.mp4"><strong>观看 FLOW 整机演示 · 0:59</strong></a> ·
  <a href="software/docs/launch/film.mp4">原版产品短片 · 1:17</a> ·
  <a href="hardware/README.md">硬件设计</a>
</p>

> **开发状态：主机原型可运行 · ESP32-S3 仅目标编译验证 · 自制 PCB 尚未生产放行。** FLOW 外形为 Blender 整机概念，屏幕来自实际原生 LVGL 主机实录；并非实体手表实拍。 [实机验收计划](software/docs/0.1.0/ROADMAP-FIELD-ACCEPTANCE.md) · [硬件状态](hardware/README.md)

**公开版本 v0.1.0。** 本仓库保留发布时完整源码与硬件文件；早期开发提交、旧 CI 和历史素材保留在原私有仓库，因此历史链接可能需要权限。公开版的新验证见 [Actions](https://github.com/QiGai77/RiOSWatch/actions)。

## 认识 RIO

RiOS 是一套为圆屏手表设计的个人 Agent 系统。按住表冠交代工作，授权的电脑或私有网关负责执行。任务进展和成果回到手腕，需要确认时由你决定。

<p align="center">
  <a href="software/docs/launch/film.mp4"><img width="100%" src="software/docs/launch/preview.gif" alt="Recorded interactions from RiOS native software"></a>
</p>

## 核心功能

下面的产品图取自实际运行的原生 LVGL 界面，外壳为示意。涉及手机、连接器及传感器的验证边界在对应功能中说明。

### 01 · Personal Agent

<img src="software/docs/launch/features/agent.jpg" width="100%" alt="RIO 首页、语音交互控制、真实本地 Pi SDK 对话">

**一块手表，一个可以持续工作的个人 Agent。** 开机先进入 RIO，而不是应用列表。按住表冠说话，也能直接输入文字；任务继续时可以回到其他应用。

- **Pi Durable 1.12.0：** 在可信主机保留会话、发起工具提案和处理分步审批。
- **模型选择：** 默认 DeepSeek，可选本人授权的 Codex 登录。腕端不储存模型密钥。
- **语音：** 可选本地常驻 faster-whisper、Piper 与预热；独立音频工作线程，支持字幕、播放、停止。
- **低延迟：** 确定性控制动作优先本地响应；复杂模型和执行任务留在电脑。既有受控主机测量中，任务控制输入 535 → 5 ms，Pi 第二次审批出现的中位数 78.6 → 28.1 ms；并非实机网络延迟。

[Agent 架构](software/docs/0.1.0/AGENT-ARCHITECTURE.md) · [语音配置](software/gateway/LOCAL_VOICE.md) · [响应测试](software/docs/0.1.0/WATCH-LATENCY.md)

<p align="center">
  <img width="100%" src="software/docs/launch/chat.gif" alt="黑白主题下的原生 RIO 对话、进度展开、模型连接和个性设置">
</p>

原生 LVGL 两次运行并排播放。[本地测试接口](software/tests/watch_profile_native.py)提供固定回复；未执行真实代码审查。新版原生界面使用 **Roboto**，保留原版动图与早期实录的原始画面。

#### 对话与个性化

快开会了，刚才的构建还在跑吗？点 **Catch me up**，RIO 会从私人网关取回当前任务、下一条提醒和未读数。查简报无需调用模型。

| 想做什么 | 在表上怎么做 |
| --- | --- |
| 看回复进度 | 点开 **Reviewing Code...** 卡片，看请求是否已发送、是否还在等待。再点收起，点 × 取消等待。 |
| 换模型 | 点顶部模型名，填入 Base URL、Model ID 和可选的 API Key，点 **Save & connect**。RIO 旁的圆点显示连接状态。 |
| 调整说话方式 | 点 **···**，从四种人设和四种语气中选择，再选 stella 或 tide。音色对网关生效，实际发声取决于语音后端。 |
| 换配色 | 在设置中选择黑色或白色，再选六种按钮强调色之一。重启后保留选择。 |

<details>
<summary>连接自己的 OpenAI 兼容推理服务</summary>

输入服务商提供的 HTTPS 地址，例如 `https://example.org/v1`。网关会补上 `/chat/completions`，也接受完整路径。网关本机可用 HTTP 回环地址。保存时会发送一条简短的测试请求，连接成功后才切换模型。

密钥仅用于当前运行会话。切换模型会清空该对话的模型上下文。清空三个字段并保存可恢复默认服务。自定义模型负责文字对话，电脑工具仍由受信任的任务流程控制。

</details>

### 02 · Tasks

<img src="software/docs/launch/features/tasks.jpg" width="100%" alt="实际编译请求的审批、两个真实本地编译任务并行和完成结果">

**离开电脑，也能接着做事。** 交代指定构建配置的项目编译、检查工作区文件等任务，RIO 在授权环境执行。上图为本地六个实际 RiOS 源码模块的两项并行编译，并非提前画好的进度。

- **真实构建：** 在已授权的电脑配置命名构建 profile 后，例如 `编译 app/debug`，由 Pi 提案并显示该项目、工作区与固定参数。腕端批准后仍需电脑本机确认；不会让模型拼任意命令，也不能加入自动批准白名单。[构建配置](software/docs/0.1.0/BUILD-PROFILES.md)
- **并行任务中心：** 独立任务卡、类型图标、动态进度、完成状态，以及截图和文件入口。
- **逐步审批：** 重要动作显示请求与范围；你可以批准、拒绝、取消。Pi 当前支持至多两个独立审批步骤。
- **真实执行与交付：** 获取进程输出、日志、截图和附件；文件进行 SHA-256 完整性校验。
- **停止与异常处理：** 可取消任务及相应本地进程，失败进入可见终态；重试需要重新审批。

<img src="software/docs/launch/task-flow.svg" width="100%" alt="请求、审批、可信主机执行、腕上交付">

[多步骤验证](software/docs/0.1.0/MULTISTEP.md) · [任务 UI](software/docs/TASK-VIEW.md)

### 03 · Personal Memory & Reminders

<img src="software/docs/launch/features/memory.jpg" width="100%" alt="真实本地记忆检索、定时提醒和任务完成通知">

**记住你交代的事情，也主动提醒你。** 个人偏好、项目事项与笔记存放在自己的网关。

- 本地记忆可检索、修改、删除；精确版本保护防止并发覆盖和误删。
- 计划提醒、待办事项、任务完成或失败通知推送到任务及通知界面。
- **Automations & Hooks：** 由主人配置周期提醒、固定本地文件校验和任务终态通知。网关在后台持久运行；腕端查看待处理状态和下一次计划时间。[规则配置](software/docs/0.1.0/AUTOMATIONS.md)
- 手机通知按应用和关键词过滤，支持勿扰和安静时段。
- 个人内容不会因为模型发起工具提案而自动共享；明确批准后才能使用。

[记忆、提醒与通知](software/docs/personal/README.md)

### 04 · RiOS Connect

<img src="software/docs/launch/features/connect.jpg" width="100%" alt="实际取消本地电脑任务、过滤通知和模拟的手机来电控制界面">

**把电脑变成你的随身工作区。** 电脑上的伴侣服务在明确授权范围内完成操作，手表负责发出请求、查看进度与收结果。

| 电脑 | Android 伴侣 |
| :--- | :--- |
| 授权终端、目录和工作区文件 | 显式配对、应用通知筛选 |
| 实时进程输出、退出状态、停止 | 来电状态、接听及挂断控制协议 |
| 文件读写、截图、可撤销配对 | 媒体状态、播放控制、限定操作接口 |

电脑和手机操作有独立权限与本机确认；当前本地执行及协议夹具已验证，完整桌面视觉代理、实际手机联机和实体通话仍需真机验收。

[工作区与设备连接](software/companion/connect/README.md) · [Android 伴侣](software/companion/android/)

### 05 · Connectors

<img src="software/docs/launch/features/connectors.svg" width="100%" alt="GitHub、Gmail、Google Calendar、Google Drive 的九种只读连接器动作示意">

RIO 可以对你授权的其他服务提出精确的查询请求。批准后由网关读取并交付结果，不自动写入服务，也不把原始返回内容自动传给模型。

| 服务 | 支持查询 |
| :--- | :--- |
| GitHub | 仓库信息、仓库搜索、Issue 列表与搜索 |
| Gmail | 邮件搜索、指定邮件头与正文 |
| Google Calendar | 未来 30 天的主要日历事件 |
| Google Drive | 文件列表及元数据 |

九种只读动作已实现并有本地验收，真实账号及 OAuth 需要本人配置；上图为能力示意，不是已登录的账号截图。

原生 Connectors 页面显示四项服务和 MCP 的真实配置/授权状态，轮询不会自动访问外部账户。

- **MCP：** 支持本人配置并已安装的本地 stdio MCP 服务，明确审批指定工具及参数后执行；不接受模型任意安装、启动命令或 URL。[接入说明](software/docs/0.1.0/MCP.md)
- **Skills：** 在腕端查看本地可用 Skills，明确选择后把指定说明交给 Agent；不会自动运行文档内的脚本。[使用说明](software/docs/0.1.0/SKILLS.md)

[连接器授权与能力](software/gateway/connectors/README.md)

### 06 · Files

<img src="software/docs/launch/features/files.jpg" width="100%" alt="真实任务编译日志列表、截图查看器及主机生成的电子表格预览示例">

**结果不只是一条文字。** 查看任务交付的日志、项目文件、截图与报告，也能通过资源管理器管理附件。

- 预览支持 PDF、Word、PowerPoint、Excel、文本、代码与 PNG/JPEG/WebP 图片。
- 由可信主机转换文档，腕端支持全屏浏览、分页与缩放，不需要在 ESP32 上运行 Office 软件。
- 任务附带的文件按权限读取，下载和结果校验与模型文本分离。

右侧为真实主机预览服务生成的电子表格样例，并非实体手表拍摄。

[文件与预览服务](software/services/document_preview/README.md)

### 07 · Everyday Watch

<img src="software/docs/launch/features/everyday.jpg" width="100%" alt="实际原生倒计时、媒体控制界面及快捷设置">

RiOS 保留常用智能手表能力，但不让这些功能抢走 Agent 的主界面。长按屏幕打开 Applications；旋转表冠用于导航，+ / − 在 AI 中继续或停止，在普通应用中用于控制。

| 分类 | 应用 |
| :--- | :--- |
| 时间与计划 | 时钟、日历、天气、闹钟、倒计时、秒表、世界时钟 |
| 媒体与手机 | 音乐控制、本地音乐、通知、电话、相机遥控入口 |
| 日常工具 | 计算器、手电筒、水平仪、噪声、电池、快捷控制、设置、关于 |
| 其他 | 文件、运动、健康、健康历史、签名小应用 |

共 28 个原生应用入口，包括 Connectors、Skills 和 Automations。实际本地 WAV 解码及计时、计算等已经过软件验证；手机媒体、实时天气和硬件输出仍依赖配置及设备。

### 08 · Wellness & Mini Apps

<img src="software/docs/launch/features/wellness.jpg" width="100%" alt="原生运动记录、未连接传感器时的健康页面及已验证签名的小应用安装">

运动记录支持室内计时及 GPS 路线输入、距离与配速；健康页面提供心率、血氧、步数等数据接口和历史。数据缺失时显示空值，不生成虚假测量。实体传感器、医学精度和真实佩戴体验尚未验证。

声明式 Mini Apps 支持签名验证、权限审阅、安装和本地数据存储；无需允许小应用任意执行脚本。已完成真实签名小应用安装及状态保存实验。

[运动与健康](software/docs/FITNESS_V3.md) · [Mini Apps SDK](software/sdk/miniapps/README.md) · [日常应用](software/docs/DAILY_APPS.md)

## 系统架构

<img src="software/docs/launch/architecture.svg" width="100%" alt="RiOS 腕端、私有网关、Pi Agent、记忆、语音与授权设备和连接器的架构关系">

手表负责即时交互，Pi 和重计算留在可信主机。密钥不写入固件；每一步重要操作有独立审批，外部连接器保持只读。

<br>

## 开发与构建

### 先体验腕端软件

Linux / WSL 安装 CMake、C/C++ 编译器和 Make 后可运行不需要模型密钥的离线主机预览。首次构建会下载固定 LVGL 源码，耗时取决于工具链与网络。以下是**主机预览**，不是可烧录固件。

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
| [**开始开发**](software/README.md) | 本地启动、语音配置、编译与设备接入 |
| [**Agent 与权限**](software/docs/0.1.0/AGENT-ARCHITECTURE.md) | 持久任务、审批和可信网关 |
| [**个人记忆**](software/docs/personal/README.md) | 记忆、提醒与通知 |
| [**硬件工程**](hardware/README.md) | 独立 KiCad、BOM、板图与工程审查文件 |

<p align="center">
  <a href="software/VERSION"><img alt="Version 0.1.0" src="https://img.shields.io/badge/version-0.1.0-1a1a1a?style=flat-square"></a>
  <a href="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml"><img alt="Host regression" src="https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml/badge.svg"></a>
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-1a1a1a?style=flat-square"></a>
</p>

> **开发状态：** 短片精选实际本地编译、审批、记忆与提醒及原生应用交互；手机与传感器使用模拟输入。不是实体手表实拍，真实语音识别未在本片验证。已有主机回归及 ESP32-S3 compile-only 证据；新版界面尚未在实体手表上验证。实体屏幕、真实个人账户、实际手机配对、续航与硬件生产仍待验收。详见[软件](software/README.md)及[硬件](hardware/README.md)。

[MIT License](LICENSE) · [Roboto OFL](software/assets/Roboto-OFL.txt) · 感谢 [Oriole](https://github.com/el/oriole)、[LVGL](https://github.com/lvgl/lvgl) 与 [Pi](https://github.com/earendil-works/pi)。[素材与署名](software/docs/ARTWORK-CREDITS.md)
