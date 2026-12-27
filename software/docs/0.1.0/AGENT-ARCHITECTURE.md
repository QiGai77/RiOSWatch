# RiOS 0.1.0 · Personal Agent

**定位：腕上原生个人 Agent。** 不在 1.43 英寸屏幕上堆砌完整桌面应用，保留 LVGL、圆屏、表冠、+/- 操作、任务中心、全屏文件预览和实时状态，电脑或云端负责较重的模型推理、文件与工作区操作。

## 系统结构

```text
ESP32-S3 · FreeRTOS / LVGL 466 × 466
   音频、语音输入、审批、任务状态、文件预览、本地应用
      │ 私有 TLS / 已认证会话
      ▼
RiOS Gateway · 认证、精确任务/提案审批、任务投影、文件交付
      │ 可信本地 JSONL · 非公网服务
      ▼
Pi Durable 1.12.0 · 持久会话、任务、模型轮次、恢复、取消、工具钩子
      │                       │
 DeepSeek（默认）      ChatGPT Codex（明确授权，可选）
      │
 工具提案 → RiOS Gateway 审批 → 本地 Connect / 文件 / 只读连接器
```

Pi 不是模拟的模型框架。实际依赖固定为 `@earendil-works/pi-durable@1.12.0`、`pi-ai@1.12.0`、`chord@1.12.0`，Node.js 22.19+。不在 ESP32 内运行 Node.js，不把模型/服务 API key 或 OAuth token 放进固件。

原型使用实际 Pi 的 SQLite 存储、提交 ID、会话恢复、任务信号和取消。每个可信主机指定的会话范围独立；原始请求 ID + 内容哈希防止重复执行。不同工作范围可并行，默认限制同时打开四个会话。模型切换使用新会话范围，不会意外继续旧模型并产生额外费用。

## 模型与语音

| 组件 | 设计 |
|---|---|
| 默认语言模型 | DeepSeek Flash，本地网关显式配置密钥 |
| 可选订阅模型 | Pi 的官方 OpenAI Codex OAuth provider，用户自行登录、授权并承担套餐限制；不会偷偷读取其他程序 token |
| 录音转文字 | 本地预置 Whisper/FunASR 适配；无本地配置时清楚提示，绝不自动回退到付费云端 |
| 播报 | 本地 TTS，优先 Piper 或系统已有语音；保持手表 PCM/WAV 合同 |
| 权限 | Pi 运行时自身不提供 OS 沙箱。RiOS 不安装默认任意 bash/read/write 工具；使用显式带 schema 的提案工具、当前会话绑定、逐次授权和原有 Connect 范围限制 |

ChatGPT Plus/Pro 的 Codex 额度不能直接变成通用 ASR/TTS API 额度。依据 [Pi 订阅登录](https://docs.earendil.com/pi/latest/subscriptions) 与 [OpenAI API 计费](https://help.openai.com/en/articles/9039756-managing-billing-for-chatgpt-and-the-api-platform)；某些符合条件的订阅可单独申领 API credits，但不是 Codex 额度的通用转化。RiOS 不依赖该福利。

## 工具和连接器

连接器与模型分离。首批为 GitHub、Gmail、Google Calendar、Drive 的只读操作；凭据由用户在可信主机明确提供。手表显示经批准的范围及结果。没有隐式邮箱发送、仓库写入、日历改动、任意外部 URL 或工具访问。普通文件与电脑/手机任务经原有精确提案、设备本机授权与执行边界。

Pi 上的工具不直接执行用户设备或云服务操作。每个会话最多连续执行两个不同的已明确请求的步骤，逐步审批。前一个任务实际结束且文件完整性校验通过后，Pi 才收到仅包含状态和校验成功布尔值的回执；第二步依然出现新的审批。邮件、文件正文、连接器返回内容不自动传给模型。由 Python Gateway 验证操作、作用域、会话 epoch、摘要等，再执行受支持的任务。用户取消时，未获批准的提案不可再次触发；已经获批开始的动作要走自身取消/结果确认规则，不能声称已撤回外部副作用。

## 实现顺序与发布门槛

1. 固定 Pi SDK 版本，真实持久会话、独立并行范围、断线/进程崩溃恢复、重放保护。
2. 接入原生 /v1/plan 与 Gateway 任务 API，原样保留审批、文件交付与失败反馈。
3. DeepSeek 与可选 Codex provider，显式预算；本地语音 ASR/TTS，真实音频测试。
4. 初批连接器（读操作），无授权时不可用；每次提案明确目标。
5. 一轮完整的 LVGL host、FreeRTOS host、ESP32-S3 目标编译和 Python/Node 回归。

真正产品级验收仍需要实体板卡、可信 TLS、实际抬腕与录音、真实账号授权、持续佩戴与外网重连测试。省电、网络断连、日常应用去留，应以真实使用而不是 UI 演示数量为准。

上游：[Pi 官方仓库](https://github.com/earendil-works/pi)，[Pi Durable 文档](https://docs.earendil.com/pi/latest/durable)。上游 MIT；Pi Durable 公共 SDK 仍实验性，禁止在未经自测时自动升级依赖。

本轮第二步审批、失败拦截和进程恢复边界见 [多步骤执行验收](MULTISTEP.md)。
