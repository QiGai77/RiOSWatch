# 腕上 Agent 响应优化

基线为 PR #2 的 61fd48b。核心不在于把更多桌面应用塞进圆屏，而在于减少不必要的等待。

## 实际测量

以下为同一云端 Linux host、真实 Pi Durable 1.12.0、官方 faux provider、真实 localhost HTTP 与实际本地文件校验的 12 次样本。**不是实际语言模型推理、实体手表无线链路或实物续航测量。**

| 路径 | 基线中位数 / 最大 | 优化中位数 / 最大 |
| --- | ---: | ---: |
| 普通文本回复（模型 fixture） | 12.3 / 16.6 ms | 12.1 / 16.6 ms |
| 首个审批提案（模型 fixture） | 14.0 / 21.0 ms | 14.1 / 21.5 ms |
| 批准第一步至第二步新审批（含真实附件 SHA-256 校验） | 78.6 / 103.8 ms | 28.1 / 54.3 ms |

第三条中位数减少约 64%。使用网关任务状态条件变量，在实际任务结束后立即获取可信结果，快速模型轮次短轮询，慢模型轮次自动回到低频。避免误报完成或重放操作。

**同一 MCU Gateway 代码的 FreeRTOS host fixture**，已在线而处于闲置等待时触发任务控制：旧版 535 ms → 新版 5 ms（5 ms UI 轮询与 mock HTTPS；单次样本，非实体手表）。二值唤醒队列合并事件，按键、聊天和语音计划完成立即唤醒网络 worker，不必等原固定 600 ms 延时。

## 手表适配

- 工作/等待审批时目标刷新间隔 200 ms，结束后保留 2 秒快速窗口，便于显示下一步骤；闲置目标间隔 900 ms，普通应用状态独立约 1200 ms。TLS 握手和网络传输仍需时间；未测实际耗电或网络吞吐。
- 快速回传不占用 LVGL UI 线程。阻塞模型请求、音频、设备服务仍为独立 worker；无新权限或隐式 API 调用。
- Pi 配置短答优先、每轮模型输出上限 512 tokens（实际有效配置取决于 provider），关闭思考层级以减少腕上等待；模型自身和语音引擎延迟未包含在表格中。
- 原生审批页显示 Step 1/Step 2、独立提案 ID 与剩余时间；并不把第一步授权继承到第二步。
- 修复网关关闭时仍有 Pi 活跃会话会误访问请求 ID 的问题；关闭逐个取消，不自动重放。

![实际 LVGL 第二个步骤审批](pi-native-second-approval.png)

复现：安装锁定依赖后运行 `python tests/benchmark_pi_local.py`、`bash device/rtos/test-host.sh`、`python tests/pi_native_integration.py /path/to/rios_watch`。本地语音模型装载仍是潜在瓶颈，现有中文 Small 模型单句真实回环见首轮验收。后续应优先优化常驻本地中文语音、首字延迟和用户中断，在真机上测 P95。

## 目标机编译

实际 ESP32-S3 Arduino CLI 1.6.1、ESP32 core 3.3.11、LVGL 9.4.0 编译链接通过。程序 2,855,279 B（4 MiB slot 的 68%），静态 RAM 199,072 B（60%）。未烧录、尚无真实无线/屏幕时延与续航验证。

[构建证据](watch-target/target-build-evidence.json) · [项目源码哈希](watch-target/target-source-hashes.json) · [暂存源码哈希](watch-target/staged-source-hashes.json)。
