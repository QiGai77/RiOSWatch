# RiOS 开发文档 / Developer documentation

## 快速入口

- [软件构建与本地运行](../README.md) / [English](../README.en.md)
- [更新日志](../../CHANGELOG.md) · [安全策略](../../SECURITY.md) · [贡献指南](../../CONTRIBUTING.md)
- [系统架构](ARCHITECTURE.md) · [Agent 与 Pi](0.1.0/AGENT-ARCHITECTURE.md)
- [本地语音](../gateway/LOCAL_VOICE.md) · [个人记忆及提醒](personal/README.md)
- [电脑与手机连接](CONNECT-V2.md) · [Android 伴侣](../companion/android/) · [授权连接器](../gateway/connectors/README.md)
- [日常应用](DAILY_APPS.md) · [任务界面](TASK-VIEW.md) · [原生界面验收](ui/README.md)
- [主机编译](HOST_BUILD.md) · [FreeRTOS / ESP32](../device/rtos/README.md) · [硬件](../device/boards/waveshare_146/README.md)

## 验证

- [0.3.0 软件可靠性与复现命令](RELIABILITY.md)

- [当前 CI](https://github.com/QiGai77/RiOSWatch/actions/workflows/host-regression.yml)
- [0.1.0 首轮验证](0.1.0/VERIFICATION.md) · [实际多步 Pi 测试](0.1.0/MULTISTEP.md) · [语音延迟](0.1.0/VOICE-LATENCY.md) · [腕上响应](0.1.0/WATCH-LATENCY.md)
- 可执行回归保留在 [tests](../tests/) 和相关模块中。使用 `bash scripts/verify-ci.sh` 重新运行。实体手表、真实账户、目标固件的最新验收与硬件生产另有独立门槛。

## 发布素材

- [最新宣传片](launch/film.mp4) · [首页](../../README.md)

## 历史资料

历史构建、早期测试截图及旧版宣传片不再复制到当前文件树。需要查证时请使用固定提交：
[0.0.1](https://github.com/QiGai77/RiOS-Watch/tree/4f7c3475642e7cf2a91645f234428627d5801d98/software/docs/0.0.1) · [V3](https://github.com/QiGai77/RiOS-Watch/tree/4f7c3475642e7cf2a91645f234428627d5801d98/software/docs/v3) · [旧版影片](https://github.com/QiGai77/RiOS-Watch/tree/4f7c3475642e7cf2a91645f234428627d5801d98/software/docs/motion) · [早期 0.1.0 影片](https://github.com/QiGai77/RiOS-Watch/tree/4f7c3475642e7cf2a91645f234428627d5801d98/software/docs/0.1.0/motion)。

所有旧资料继续保留于 Git 历史，当前可执行测试与硬件文件未删除。
