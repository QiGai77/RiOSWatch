> Historical evidence for the retired custom PCB, retained for traceability. The current target is [Waveshare 1.46](../../device/boards/waveshare_146/README.md). No claims here qualify the new physical board.

# RiOS 工程验收索引

2026-12-27 · 关于 [PR #9](https://github.com/QiGai77/RiOS-Watch/pull/9) 的可复核记录。以下结果关联固定提交与 CI，非当前版本的自动评分；以 Actions 最新结果为准。主机验证、目标编译和实体设备验收始终分开。

## 版本证据

| 提交 | 验证项目 | 可复核结果 |
| --- | --- | --- |
| [09b7b2c](https://github.com/QiGai77/RiOS-Watch/commit/09b7b2c) | 通知时间竞态 | 真实 HTTP 通知回归 8/8 |
| [3f4ace4](https://github.com/QiGai77/RiOS-Watch/commit/3f4ace4) | 项目编译、记忆 CAS | 双审批、命名构建及实际 C 编译；本机独立确认 |
| [dc32207](https://github.com/QiGai77/RiOS-Watch/actions/runs/52083657264) | 目标编译、语音取消与电话租约 | Host 与目标 CI 全绿，ESP32-S3 compile-only |
| [a039a46](https://github.com/QiGai77/RiOS-Watch/actions/runs/52085947530) | MCP | 实际 SDK stdio、Pi Durable 1.12.0、精确审批与附件 |
| [b4e0928](https://github.com/QiGai77/RiOS-Watch/actions/runs/52086734936) | Skills | 实际原生入口与主人显式选择的技能文档 |
| [1ded345](https://github.com/QiGai77/RiOS-Watch/actions/runs/52088466502) | Automations 与 Hooks | 实际周期提醒、固定文件 hash、持久规则与本地通知 |
| [43111a3](https://github.com/QiGai77/RiOS-Watch/actions/runs/52089258910) | 长范围审批 | LVGL 真正触摸、完整范围及远程二次确认回归 |
| [1f44353](https://github.com/QiGai77/RiOS-Watch/actions/runs/52090067286) | 终端任务 | 固定 profile 真实编译、非零退出、停止、断线重连与日志交付；全量 CTest 30/30、Python 196/196、连接器 19/19 |
| [1bcfec9](https://github.com/QiGai77/RiOS-Watch/actions/runs/52091010755) | Android debug APK | JDK 17、Gradle 8.9、AGP 8.7.3、SDK 35；租约和权限策略检查通过，真实 APK 编译与 v2 签名校验通过 |
| [320688d / da4d5db](https://github.com/QiGai77/RiOS-Watch/actions/runs/52093898068) | 离线提醒与有效测试 | 最小离线提醒预同步、已认证同身份重连、取消及会话隔离；Release 测试断言启用，完整 CI 全绿 |
| [66d3b02 / a714e4c](https://github.com/QiGai77/RiOS-Watch/actions/runs/52095025553) | 审批、任务状态和腕端摘要 | 真实原生文档与审批回归、任务终态及附件防迟到覆盖；文档首段摘录且保留全屏预览 |
| [4f304a3](https://github.com/QiGai77/RiOS-Watch/actions/runs/52096544686) | **软件 Demo 基线** | CTest 30/30、Python 197/197、连接器 19/19；MCU 模拟、本地 HTTP、ESP32 交叉编译与独立 Android CI 均通过。网关失败退避及认证重连专项通过 |

### ESP32-S3 目标编译

[软件 Demo 基线 4f304a3 的编译日志](https://github.com/QiGai77/RiOS-Watch/actions/runs/52096544686/job/161087442742)：

- Arduino CLI 1.6.1，ESP32 core 3.3.11，固定 LVGL。
- 板型 `rios-r31-main-r29-ppg-r32-crown`；[统一板型合同](../../device/boards/waveshare_146/README.md)，双 4 MiB 槽。
- 镜像 2,908,016 B；静态 RAM 203,088 B（61%）。源清单 SHA-256 `2bd40bc938e8381bdedf217deb8b8387234fefe098513e64a09e9b11ebe69e87`。
- 暂存清单 SHA-256 `a7ec3824240211e2109865c936f3aa0f65d96d7dba6800564252c0f09962b0bb`。
- MCU 夹具模拟 HTTP 故障：退避 901 ms、1800 ms，旧会话清除，认证重连恢复正常轮询；健康态控制 5 ms（模拟 HTTP、UI 5 ms 轮询，**不是无线或真机延迟**）。
- 本机 WSL GCC AddressSanitizer + UndefinedBehaviorSanitizer（`detect_leaks=1`、`halt_on_error=1`）实际 MCU gateway host 夹具回归通过，含阻塞聊天、20 次连续会话、任务取消、连接身份隔离与重连、正常退出；未发现 sanitizer 报告。是有限主机内存安全检查，不是 ESP32 长时间堆测。
- 输出为 `flashable:false`。不等价于可烧录设备端 BSP、运行时堆余量、屏幕/传感器或整机功能。

### Android

[固定提交 1bcfec9 的 Android 日志](https://github.com/QiGai77/RiOS-Watch/actions/runs/52091010755/job/161069570778)；云端 debug APK SHA-256 `dbf2acb6830667cc55dbbe7d7f5d497c74653afd027914dd74fd15d3b28d2b59`，本地 Windows 验证与云端 debug 签名不同。最新基线 [4f304a3 Android CI](https://github.com/QiGai77/RiOS-Watch/actions/runs/52096544748) 成功（真实 debug build 52 秒）。未部署到手机，仍须验证实际后台回收、通知时延、真实系统关联和通话。见 [Android 伴侣](../../companion/android/README.md)。

## 当前交付范围

软件以可交互 Demo 和实际编译、自动化测试、模拟联调为当前验收范围。板级接口和真实硬件适配随硬件工程修订同步更新；待实物完成后才进行真实设备验收。不以理论测试推定续航、语音质量或健康指标准确性。

## 运行条件与边界

原生主机测试使用真实 LVGL 及本地 HTTP/SQLite，Pi 用真实 SDK 配合固定模型夹具；没有调用用户的付费模型、私人账户或真实授权设备。Web 模拟器验收不能折算为 MCU 覆盖率。ESP32 编译只证明该固定输入可以编译链接，不能证明佩戴使用。

**硬件 REVIEW-HOLD**：原 5c704d0 独立评审三板 ERC/DRC error=0、主板库差异警告 3，31/31 制造文件关键指令吻合，未连接实体。仍待屏幕配对与实际针序/供电/初始化、三线电芯 NTC/保护与峰值、装配/天线/光学/声腔、表冠及加减键 RTC 唤醒、实际静态及动态耗电验证。原始 DNP 隔离保留；不要按 Gerber 或 DRC 0 推定可生产。见 [硬件状态](../../device/boards/waveshare_146/README.md) 与 [7 天实机验收路线](ROADMAP-FIELD-ACCEPTANCE.md)。

## 复跑入口（在软件目录）

- 主机：`bash scripts/verify-ci.sh`（需仓库指定主机依赖）。
- ESP32：`bash device/rtos/build-rtos.sh . build-rtos`，遵循 [目标说明](../../device/rtos/README.md)，**仅编译**。
- Android：进入 `companion/android`，`gradle --no-daemon assembleDebug`、`bash test-lease.sh`。
- 最新真实测试可查看 [Actions](https://github.com/QiGai77/RiOSWatch/actions)，不以截图、历史日志或编译夹具冒充实体测试。
