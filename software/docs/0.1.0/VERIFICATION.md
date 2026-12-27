# RiOS 0.1.0 · Personal Agent 首轮验收

> 以下为初始 0.1.0 结果。后续多步骤与腕上响应优化见 [MULTISTEP](MULTISTEP.md) 和 [WATCH-LATENCY](WATCH-LATENCY.md)。

基线：0.0.1 稳定性修复提交 `8a38250b3d18157c68502b204407b94b96b48f49`。本版本将 Pi Durable 作为 `rios.py` 主启动入口默认的 Agent 引擎；明确选择 `--agent-engine native` 可使用旧兼容引擎。没有自动切换到付费模型。

## 真实验证

| 项目 | 结果 |
|---|---|
| 原生 LVGL 9.4.0 固定依赖 CMake 编译与回归 | 25/25 通过 |
| Python 原有与新增 gateway、Agent、语音、设备、文件测试 | 119/119 通过，包含真实原生帧 |
| 连接器独立测试 | 16/16 通过：真实本地 HTTP、审批、重放、取消、固定 HTTPS API transport fixture、OAuth 配置边界、结果 JSON 文件交付 |
| Pi SDK 1.12.0（Node 24.24.0） | 7/7 通过：实际 SDK SQLite/会话、并行、身份冲突、信号审批、拒绝、取消；实际子进程 SIGKILL 后恢复 |
| 原生手表到 Pi 端到端 | 实际 LVGL 指针打开对话并输入；通过真实本地 HTTP 和 Pi fixture 生成回复；精确审批后计算真实文件 SHA-256，拒绝则不执行 |
| FreeRTOS Host 合同 | 8/8 通过，100 次快速 PTT、20 次连续对话、取消、独立 worker、通知映射等基线保留 |
| Web 模拟器 | 12/12 单元，麦克风与并行任务 smoke 通过；未运行额外 Playwright 图形测试 |
| Android | JDK17、SDK35、aapt2/D8 打包及本地 fixture 签名验证通过；未安装实机；正式 Gradle 依赖解析此前因环境问题未通过 |
| 真正 ESP32-S3 Xtensa 目标 | Arduino CLI 1.6.1 / ESP32 3.3.11 / LVGL 9.4.0 编译链接通过；编译器报告 2,854,003 B / 4 MiB（68%），落盘镜像 2,854,256 B；静态 RAM 199,064 B（60%）；73 份实际源文件 SHA-256 与构建一致；未烧录 |

[目标构建证据](target/target-build-evidence.json) · [源文件 SHA](target/target-source-hashes.json) · [暂存源 SHA](target/staged-source-hashes.json)

截图为实际编译的原生 LVGL 测试程序输出，非概念设计图：

| Pi 对话 | Pi 生成的精确审批 |
| :--: | :--: |
| ![chat](pi-native-chat.png) | ![approval](pi-native-approval.png) |

### 本地语音真实回环

Linux CPU int8 faster-whisper 1.2.1 + Piper 1.9.2。使用已经本地准备的模型权重，通过实际认证 HTTP 合成 WAV 后转写。英语 tiny 测试通过；中文 tiny/base 有同音字误识，**中文 Small 模型通过**（合成 0.965 s / 识别 5.345 s，2.74 s / 131,562 B 的 24 kHz 单声道 PCM16 WAV），识别为“你好,这是一条本地语音测试”，0 次云端语音调用。详见 [本地语音验收](../../gateway/LOCAL_VOICE.md)。单句合成回环不代表实体麦克风、噪声、唤醒与实地续航。

## 功能边界

- Pi SDK 和 Gateway 的进程间链路是真实运行。模型回归使用 SDK 的 faux provider（不是实际 ChatGPT/DeepSeek 付费推理）。订阅 provider 目录及本地存储配置已验证，实际 OAuth 登录必须所有者完成。
- GitHub、Gmail、Calendar、Drive 的九个**只读**动作接入 Gateway 审批和可下载文件：连接器测试用受控 HTTP adapter，未访问真实账户。用户授权前显示未配置，令牌过期后需要重新授权。
- Pi 每一轮最多一个经原有 Gateway 审批的提案，模型只收到审批/派发凭证；真实动作结果作为受认证任务和文件交付，不会擅自把 Gmail、文件等内容发送给模型。复杂既有 Agent V2 工作流继续可用。下一阶段须把明确授权的数据流、真实工具结果、并行计划、持续记忆和后续推理做成可验证的连续任务循环。
- 默认 Pi 入口要求已安装固定版本 SDK、私有配置及所有者模型授权，否则清楚报错，不自动回退到其他计费模型。旧网关使用 `--agent-engine native` 显式选择。
- Pi 的本地模型调用数受预算约束；禁止 SDK provider 内层重试；Device Connect 仍要求本机精确二次审批。
- 未使用用户真实 API 密钥、邮箱、仓库授权、通话或支付，未烧录 ESP32 或安装真实 Android。防水、实际续航、传感器、GPS、麦克风和扬声器的实物验收都未完成。

## 复现入口

```sh
npm --prefix gateway/pi_agent ci --ignore-scripts
npm --prefix gateway/pi_agent test
python -m unittest discover -s gateway/connectors/tests -v
python -m unittest -v gateway.test_pi_bridge gateway.test_local_voice
python tests/pi_native_integration.py /absolute/path/rios_watch
bash device/rtos/test-host.sh
bash device/rtos/build-rtos.sh . build-rtos
```

现有 `scripts/verify-v3.sh` 仍可运行基础回归。主机模型授权、连接器和语音部署见 [Agent 架构](AGENT-ARCHITECTURE.md) 与 README。
