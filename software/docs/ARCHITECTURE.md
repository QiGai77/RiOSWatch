# RiOSWatch · 软件架构与维护边界

RiOSWatch 源于 Oriole R11 视觉基线的独立 LVGL 9.4 原生软件移植；保留原有视觉署名。RiOSWatch 的生产硬件目标仍是 Waveshare ESP32-S3-Touch-LCD-1.46。手表执行 UI、状态和外设控制，重型推理与工具行动留在主人自己的 Gateway。本文描述重构后的源码入口，不将软件测试等同于实体板认证。

## 谁拥有状态

```mermaid
flowchart LR
  UI["原生 LVGL UI<br/>source skin / fallback"] -->|"用户意图"| App["腕端 AppState<br/>唯一 UI owner"]
  App <--> Wire["Host / ESP32 transport<br/>同一协议路由"]
  Wire <--> HTTP["Gateway HTTP<br/>鉴权 / 解码 / epoch"]
  HTTP --> G["Gateway coordinator<br/>condition + 任务 / 对话状态"]
  G --> P["Planner coordinator<br/>RLock + 审批 / turn / replay"]
  P --> M["Pi Durable / native / model providers"]
  P --> T["Exact approval → task / connector / companion"]
  G --> A["Verified artifacts / private ledger"]
  App <-->|"有界队列 / mailbox"| RTOS["RTOS + BSP<br/>display / touch / audio / sensor"]
```

- `AppState` 是**唯一**腕端状态所有者。Input、View、Connection、Notices、Tasks、Chat、Daily 分组，无并行 UI 副本。大型预览缓存及状态通过显式非拷贝构造保存在 BSS，保留默认值而不将整个状态映射成 Flash 初始化数据。只有 UI-owner 线程可以写它；RTOS worker 必须经过原有有界队列、带 epoch 的公开 ingress API。LVGL 对象由对应视图生命周期管理。
- Gateway `cv` 负责会话、任务、文件发布和 worker 状态；Planner `lock` 负责审批/取消、模型 turn、重放和工作流。协调器持有原有锁和数据；服务函数不另建相同状态或锁。保持既有锁顺序（例如 Planner 的通知在释放 planner lock 后进入 Gateway condition）。不可在持锁状态下新增网络/provider 阻塞。
- 同一请求身份、明确终态、硬性容量、超时与原有审批语义不得因为移动代码而改变。Host 和 MCU 的天气辅助 worker 对已经出队、仍在执行的优先通话/任务/审批请求也必须让行。手表断网的“远端停止未确认”不是成功取消；不能用 UI 状态替代真实服务回执。

## 源码地图

```text
software/
  src/
    app/         AppState、日常定时、聊天/配置
      events/    输入意图分发及各业务域
      remote/    认证快照、回执及预览 ingress
      views/     LVGL 页面及审批/附件/提醒视图
    apps/        原生应用创建/更新/控件与 source skin，业务状态不在视图里复制
    ui/          聊天、首页、Tasks、灵动岛、设置、SVG bridge 及素材接合
    services/    本地音乐、健身、文档、小程序
    platform/    Host 入口（不进入 MCU）
    app-sources.txt       Host 与 MCU 共用的源码清单
  include/       稳定 C/C++ 接口及 MCU 可用的协议与业务常量
  native/        Host 传输实现（测试真实 Gateway）
  device/
    boards/waveshare_146/  唯一活动板型 BSP
    rtos/firmware/        MCU 运行任务与资源控制
    rtos/scripts/         staging、工具链、provision、自检
    legacy/               旧 ESP32 实验代码，不参与活动构建
  gateway/
    http_utils.py / providers.py / http_server.py    共享请求与文件、模型、HTTP/TLS
    approval_fsm.py / tool_executor.py                审批状态与精确执行
    planner_async.py / pi_orchestrator.py             异步计划与 Pi 多步工作流
    agent_v2/   现有兼容 Agent 工作流
    pi_agent/   固定 Pi SDK sidecar 与独立测试
    connectors/ 只读连接器
    lifecycle.py       SQLite replay/tombstone 合同
    connect_v2.py / connect_contract.py / connect_artifacts.py / connect_jobs.py
    phone_link.py / phone_contract.py / phone_events.py / phone_http.py
    personal_* / owner_* / mcp_stdio.py
    rio_gateway.py / agent_planner.py    状态协调及兼容公开入口
  companion/     PC 与 Android 授权桥，不继承 Gateway token
  services/      gateway 服务与文档转换
  tests/         原生、端到端、回归与协议测试
  docs/          用户手册、设计、历史证据（archive 为历史一次性脚本）
```

### Gateway / Planner

| 模块 | 单一职责 |
| --- | --- |
| http_utils.py | 请求限制、错误、严格解码、文件与音频/图片校验。 |
| providers.py | 外部模型和语音、严谨响应解析与请求边界。 |
| rio_gateway.py | Gateway 会话、任务协调、按类型执行及关闭。 |
| http_server.py | 鉴权、各域 HTTP 路由、TLS listener 和 server 生命周期。 |
| approval_fsm.py | 不可变 Proposal、digest、TrustPolicyStore、CancelReceiptStore 与 ProposalStore。 |
| tool_executor.py | schema、行动验证与单次精确授权后的执行。 |
| agent_planner.py | Planner 状态协调、模型选择与兼容入口。 |
| planner_async.py | 有界异步计划、通知回执及取消后的状态投影。 |
| pi_orchestrator.py | 多步骤 Pi 任务与结果回传、审批后的续进。 |
| connect_contract.py / connect_artifacts.py / connect_jobs.py | Connect 请求契约、独立附件验证及任务执行；状态仍归 ConnectGateway。 |
| phone_contract.py / phone_events.py / phone_http.py | 手机链路协议、事件校验与投影、HTTP 路由；PhoneLink 保持唯一会话状态和锁。 |

保留 PR #9 的后端模块及兼容别名；不再引入另一套 runtime/planning 实现。原始入口 `python software/rios.py`、`python software/gateway/rio_gateway.py --help` 与既有类/函数导入保持。修改底层模块时需同时验证真实入口、兼容 import 和版本检查。后端保留原有 monkeypatch 与故障注入测试契约，不因目录迁移降低测试要求。

### 腕端模块

`src/app/rio_app_state.h` 定义带类型的、固定容量的私有状态组；`rio_app.cpp` 持有唯一实例并明确初始化、expire-before-actions、生命周期顺序；事件、时钟、聊天、服务接入、渲染分别在相应文件。仍保持原有 `rio_app.h` ABI。后续避免扩大私有状态的跨模块访问范围，新增应用应只读取模型并派发意图。

第二阶段把大型事件入口改成单一 admission/router，统一检查 epoch，统一刷新 dirty/background 状态。导航、任务生命周期（含 Stop 的跨域优先级）、对话、媒体/电话、审批、设置/重连、灵动岛和本地应用控制分别实现于 `src/app/events/rio_app_event_*.cpp`、`src/app/events/rio_app_controls.cpp`；`src/app/events/rio_app_event_domains.h` 声明每一域实际需要的状态组。`rio_app_state.h` 提供状态类型与 core 操作，但不声明全局实例；只有 `rio_app_internal.h` 暴露 UI owner 用的实例。各事件文件通过显式引用访问需要的状态，不直接访问全局对象。`RioModel` 仍是整体 UI 投影，core 操作仍由 UI owner 执行，这不是独立线程/独立状态副本。

`src/apps` 采用明确的视图模块：fallback 入口 / 控件 / layout / refresh，与 SVG source skin 的入口 / 控件 / layout / refresh 分开。公共业务判断（例如秒表饱和与共享扬声器占用）放在 `include/rio_daily.h`、`include/rio_local_music.h`，两套渲染使用相同的判定。不要把改变设备状态的操作偷偷放在 refresh 中。

两套应用刷新入口现在只处理公共视图前置操作与分发；时间、媒体、健康、系统和 Agent/服务域各自保留原有显示/交互更新逻辑。各刷新函数接收只读 `RioModel`（原生 SVG 入口保留自己的既有视图快照），不取得全局 AppState。`app_domain_contract` 检查所有 UI action 的唯一分发、各域刷新 case 一致性，以及事件域不能重新引入全局 owner 头文件。功能行为继续由原生与 RTOS 回归验证。

`include/rio_gateway_routes.h` 是 Host 和 MCU 两个传输实现的共同路由字典；`rio_doc_wire.h` 仍为共用文档协议。Host 采用其平台 HTTP 与 JSON；MCU 保留有界解析器与固定资源策略。二者不应仅为了形式上的统一而把 Host 的大 JSON 分配引入 ESP32。后续协议修改必须通过双端共用的 fixture 与一致行为检查。

### 第三阶段：通讯、远端状态与视图生命周期

| 模块 | 职责及不变量 |
| --- | --- |
| `native/rio_gateway_host.cpp` | Host 唯一协调器，管理 worker、优先队列、请求 ID、session/epoch；只有 `pump()` 可更新 UI。 |
| `native/rio_gateway_http.*` | 每次请求独立 WinHTTP/libcurl 句柄，仅可信 loopback，禁止重定向、代理，约束响应大小、类型、重复头及取消标记；不持有任务状态。 |
| `native/rio_gateway_snapshot.*` | 纯 JSON → typed snapshot；拒绝重复键、无效 scope、非整数、越界后回绕的进度和空任务标题。失败不得发布任何快照。 |
| `native/rio_gateway_watch.*` | UI owner 的可选服务投影与通知/曲目 ID 映射；会话更换时清空，不能在 worker 上修改。 |
| `src/app/remote/rio_app_remote.cpp` | 会话、认证 epoch、断线与离线 cue 生命周期。 |
| `src/app/remote/rio_app_remote_services.cpp` | 服务快照先完整只读校验，再写入 model、通知去重与服务序号。 |
| `src/app/remote/rio_app_remote_tasks.cpp` | 任务身份、状态序列、pending/receipt；只有最新任务状态确认结果。 |
| `src/app/remote/rio_app_remote_approval.cpp` | 审批 ID、TTL、显示和决策回执；拒绝过期/不匹配，不自动重发。 |
| `src/app/remote/rio_app_remote_attachments.cpp` | 附件身份、metadata 和 RGB565；严格匹配 epoch/task/attachment/nonce，先校验后复制。 |
| `src/app/remote/rio_app_remote_contract.h` | 统一远端序号准入；拒绝的快照不得消耗 seq。 |
| `src/app/views/rio_app_render.cpp` | 单一 UI 页面生命周期，统一 create/refresh/destroy、再更新前景 overlay。 |
| `src/app/views/rio_app_view_{common,approval,attachments,overlays}.cpp` | 通用 LVGL 控件、审批 view、附件 view、提醒层；仅 UI owner；回调只派发 intent，不直接联网。 |

Host 的 HTTP 和解析单元不调用 AppState 或 LVGL；MCU 独立保留其有界解析与 RTOS 队列，避免将桌面动态 JSON 内存结构带入设备。`include/rio_task_wire.h` 是双方共用任务类型词汇（computer/phone 不再落入 Host 的通用类型）。`snapshot_decoder_parity` 将相同 JSON 字节送入两个真实生产解析器，`native_snapshot_fence` 用独立本地 HTTP 服务注入畸形进度。对跨模块协议修改使用真正的 native HTTP/RTOS 测试，不以仅静态检查替代。头文件给出线程/状态归属，源文件开头描述职责和失败边界。

## 公共界面与设备契约

- `include/rio_ui.h` 仍定义 `RioModel`、`RioTask`、`RioDispatch`，最多六个可见任务。任务 ID 稳定；进度 -1 表示不确定。附件个数或截图不等于任务完成。
- `include/rio_app.h` 保持现有 ABI；实体服务应使用带有效 epoch 的 `rio_app_set_service_session[_transport]` 和 scoped 更新，旧未 scoped 的 demo 接口不能授权真实操作。输入事件接入原有有界队列。创建/刷新/删除 LVGL 视图依然由唯一 UI 线程处理。
- 逻辑坐标 466 × 466，由 Waveshare BSP 映射到物理 412 × 412。Host framebuffer 验证不能当作面板、电源、传感器或真机测量。原始视觉及设备接口演进可在 Git 历史中查看。
- 本地计时器、秒表、闹钟不依赖模型。真实时间源、接入外设/RTC、掉电、功耗及长时间佩戴仍须实物证据；见 [设备端口](../device/README.md) 和 [验收范围](ACCEPTANCE.md)。

## 构建守门与验证

- Host CMake 与 MCU target_manifest 都读取 `src/app-sources.txt`。源码、私有头文件新增/移除必须更新清单，两个构建入口都拒绝遗漏/多余/重复项。Host 专用入口不进入 ESP32；staging 的文件名碰撞仍然拒绝。真实 staging 记录源与输出哈希。
- 确保所有改动涉及的故障注入断言仍运行。使用 `scripts/verify-ci.sh` 运行 LVGL、Gateway、真实本地 Pi SDK fixture、连接器、文档/Web 和 RTOS 宿主验证；使用已有唯一 `device/rtos/build-rtos.sh` 验证 ESP32-S3 编译。编译结果仍为 compile-only / flashable:false。
- 原生界面代码不以压缩行数为目标。拆分和格式化可能增加物理行数，但每个文件有明确用途。对于生成字体、像素、词库等，不手动拆分其生成数据或重新生成内容来伪造缩减。
- 固件仍须检查 4 MiB 实际应用槽余量、运行时内存、重连/离线、RTC/语音/Input 等真机测试。重构不能保证没有 bug；保留失败-复现-修正-回归的工程流程。

## 进一步演进

保持公开协议与状态机测试稳定，再逐步缩小模块私有状态接口、统一 Host/MCU 的更多协议测试向量、控制固件尺寸。不要在同一次重构中合并未验证的模型、驱动或电源功能。PR #8 的硬件工作应独立核验，合并后重跑同一 Host/目标全套测试；在实体板通过前不发布可烧录正式固件。

## 固件体积与视觉资源

ESP32-S3 固件构建采用 GCC 的 `-Oz` 体积优化，并关闭项目和原生测试未使用的 LVGL 控件（保留实际使用的控件、日历及键盘依赖）。不扩大两个 4 MiB OTA 分区，不修改 SVG 资源分区及原始素材。

`device/rtos/scripts/compact_visual_assets.py` 只改写经过校验的临时 staging 源码：将 60 组字体位图、图像与光环索引合成四字节对齐的无损 zlib 资源块，原始字形指标、颜色、像素、布局与 LVGL 描述符语义不变；光环跨度表的整数值也保持不变。`rio_compact_visual_init()` 由 BSP 在任何 LVGL 初始化前调用；一次分配 PSRAM，ROM 解码后先检查长度与 SHA-256，再绑定资源。417 个 SVG 字体描述符保持 flash 中的只读数据，仅在取 glyph bitmap 时在 UI 线程栈上复制当前描述符并使用同一资源指针，避免常驻约 10 KiB 内部 RAM。分配或完整性失败时退出启动，不发布半解码资源。无 CPU/GPU 每帧解压；该缓冲随固件生命周期保留。

这会用约 1.43 MiB PSRAM 换取应用分区空间，不把编译/宿主校验当作真机的启动耗时、功耗或运行时内存验证。构建证据 `compact-visual-evidence.json` 记录每段原始资源哈希、偏移和压缩大小，原始第三方 LVGL 固定提交不被直接修改。`check_firmware_budget.py` 核对实际镜像 SHA-256 与长度，目标 CI 强制应用镜像不超过 4 MiB 的 70%。
