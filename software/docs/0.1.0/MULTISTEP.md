# RiOS 0.1.0 · Agent 连续任务增量

本轮基于 PR #2 的实际 Pi Durable 1.12.0，不改手表 UI、固件或硬件接口。

## 真正的多步骤执行

```text
原始用户请求
  -> Pi 提案 #1 -> 手表精确审批 -> Gateway 执行
  -> 完成并验证实际文件 -> 仅状态/校验布尔值回执
  -> Pi 提案 #2（仍限定原请求）-> 手表新审批
  -> Gateway 执行和验证 -> Pi 结束 / 运行状态
```

- 一个请求最多两个不同步骤，每步独立确认；不会自动重复前一步。
- 实际文件、邮件、连接器返回正文、文件摘要和凭证不进入 Pi 模型。
- 拒绝、取消、校验失败、未知结果或过期均阻止后续执行。
- 原有 GET /v1/snapshot 自动给原生任务页呈现下一审批；新增经 Bearer 和会话 epoch 校验的 GET /v1/plan/runs/<request-id>，可查询真实任务 ID、审批 ID、校验状态和模型结束文本。
- 模型文本与实际任务结果分开；手表文件交付依然以真实附件为准。
- SDK 进程崩溃前已持久化的结果及等待审批能在原存储恢复；生产 Gateway 不能自动重连，因此断开时停止编排，不重放已执行步骤。完整网关重启仍旋转 epoch。
- 单个手表当前只展示一个待审批提案；不同请求暂不提供同时展开的审批队列。真实账户和实体手表仍未验收。

## 原生交互验证

![原生 LVGL 第二步审批](pi-native-second-approval.png)

实际 LVGL 466×466 host，通过原 HTTP gateway 与真实 Pi SDK 的确定性模型 fixture，先批准 report.txt 的 SHA-256 任务，在真实文件交付后显示独立的 second.txt 审批，再批准第二步。两份 SHA-256 附件均以实际内容重新验证。未调用付费模型。

测试还覆盖错误摘要、二步拒绝、二步取消和原有提案失效；模拟损坏的附件无法触发第二步。Node 进程在第二步待审批期间 SIGKILL，重开相同 SQLite 存储后恢复同一提交和审批摘要，旧信号被拒绝，不重复已完成操作。

## 运行

```sh
npm --prefix gateway/pi_agent test
python -m unittest -v gateway.test_pi_bridge gateway.test_agent_planner
python tests/pi_native_integration.py /path/to/rios_watch
```

实机文件、连接器、模型及外网质量需要用户自行授权并进行实体测试；该测试仅使用受控模型和本地真实文件。
