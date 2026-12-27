# RiOS Watch · 聚焦 Agent 腕端与户外实测验收路线

针对「安全与手腕交互摩擦」「语音响应链路」「离桌网络断层」及「功能范围聚焦」，本阶段收敛与演进策略如下：

## 1. 聚焦核心：裁剪非核心重包袱
- **移除 `gateway/payment_v2/`**：手表当前阶段不承担支付二维码/收据账本职责，聚焦个人 Agent 派活、通知过滤与审批闭环。
- **移除 `gateway/agent_v2/kicad.py`**：不在腕端 Agent 工具链中内嵌 KiCad Edge.Cuts DXF 导出。

## 2. 分层信任（Tiered Trust）
- 接口：`GET /v1/policy/trust`、`POST /v1/policy/trust`（需持有有效 `Authorization` 与 `X-RIO-Session`）。
- 默认策略：**全部闭环 fail-closed**（`auto_approve_readonly = []`），保持向后兼容。
- 当用户显式确认（`confirm: true`）将特定只读动作（如 `hash`、`pc.list_text_files`、`android.usb_status`、`github.repos`、`github.repo_search`、`gmail.search`、`calendar.events`、`drive.files`）加入白名单后，`/v1/plan` 在生成不可变 SHA-256 Digest 后自动放行执行并返回 `auto_approved: true`。
- **硬边界**：任何写操作、终端命令（`terminal.run`）、GUI 点击（`windows.client_click` / `android.app_tap`）与文件生成均禁止加入自动放行列表（`400 action_not_readonly`）。

## 3. 本地确定性 Fast-Path（零 LLM 延迟直通）
- 模块：`gateway/fast_path.py`
- 高频腕端短指令在 `/v1/plan` 入口直接命中本地确定性处理器，**不调用大模型、网关在本地或网络可达时可用、支持 `request_id` 幂等重放**：
  - 停止当前任务：`停止任务` / `取消任务` / `stop task` / `cancel task`
  - 查看任务状态：`任务状态` / `查看任务` / `task status` / `list tasks`
  - 未读通知摘要：`未读通知` / `查看通知` / `unread notifications`（仅返回标题与数量，不泄露正文）
  - 当前时间：`现在几点` / `当前时间` / `what time is it`

## 4. 腕端文档摘要与接力（Summary + Handoff）
- 接口：`GET /v1/tasks/<task>/attachments/<aid>/document/summary`
- 在 1.43 英寸圆屏上优先返回首屏清洗后的短摘要（≤240 字符）与 `handoff_recommended` 标记，为多页文档提供交接建议，而不是在手表上强行缩放长文档。此接口已提供摘要和接力建议元数据；真实一键转送与腕端入口需单独验收。

## 5. 户外拓扑与 7 天真机佩戴验收清单
- **户外网络中继（目标，尚非真机验收）**：计划验证 `Watch (BLE / Wi-Fi) → Android Companion → 私有网关（WireGuard / Tailscale 认证隧道）`，摆脱对书桌 10 米局域网的依赖。
- **7 天真机佩戴验收（尚未执行）**（先使用市售 ESP32-S3 AMOLED 圆屏成品开发板验证，再冻结自研主板）：
  1. 连续 7 天日常佩戴，统计每日有效语音派活与审批完成次数（目标 ≥20 次/周）。
  2. 记录真实户外 4G/5G 弱网切换下的断连恢复耗时与续航表现。
  3. 验证抬腕 3 秒内完成「指令确认 / 通知筛选 / 急停」的交互成功率。


## 6. 独立评审后：先完成真正的构建闭环

- 已加入 [owner-local build profiles](BUILD-PROFILES.md)，默认不配置、不会把任意 shell 交给模型。命名 profile 的固定 argv/cwd/timeout 经腕端精确审批和电脑本机独立审批；实际输出和退出码进入任务附件，停止与重试受现有权限和状态机约束。
- 外部 Agent 通知用共同实时时钟对齐真实子进程测试；保持未来与过期事件拒绝，提供可选脱敏失败类别。
- 个人记忆 V1/V2 HTTP 编辑必须明确并发策略：精确 expected_revision 或明确 unconditional:true，并保持 confirm:true。
- 现有评审复跑表明 ESP32-S3 目标能够编译链接，但源板的屏幕、电池、装配、唤醒和真实传感器仍需要独立验收；现有 Gerber 均维持 REVIEW-HOLD。任何板级/目标编译成功都不替真实首次点亮、睡眠唤醒、连接和电流测试签字。
