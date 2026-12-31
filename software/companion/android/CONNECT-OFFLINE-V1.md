# RiOS Connect · 离线首版
本地开发分支：`feat/rios-connect-offline-v1`（基于 PR #16 的可信设备/HTTPS 实现）。设计图是美术参考，业务入口为 RIO、任务、文件、手表；不是八步强制配对。

## 目录及职责
- `MainActivity`：原生四入口、输入、Android 分享/附件/拍照回调、通知深链；不强制开启蓝牙、网关或模型。
- `TaskFilePages`：离线任务、实验表单、附件、PDF 版本、搜索/收藏/预览/系统导出与分享。
- `WatchPages`：系统关联选择、显式连接/断开/解绑、能力驱动操作、卡片与提醒。
- `LocalCompanionStore`：SQLite 本地任务/文件来源/卡片最新版本与回执；本机提醒和腕上同步数据分离。
- `ExperimentPdf`：原生 A4 PDF；中文、缺失字段、文字分页、受限照片缩放/EXIF 方向，无模型推测。
- `BleCompanionClient`：有界 GATT 客户端，系统配对、订阅、握手、串行请求、回执、已知设备重连。
- `BleCompanionService`：前台服务、腕上实验任务去重、通知直达任务、最新版本 outbox、不可确认的失败不冒充成功；终止错误不会堵住其他条目。
- `LocalWatchPolicy`：默认关闭，本地通知来源白名单，不自动降级成 HTTPS 转发。
- `GatewayActivity`/原 `PhoneSession`/现有服务：保持 PR16 的独立私有 HTTPS 会话和审批、设备授权、回执逻辑，不把 Android 系统关联等同于网关授权。
- `CaptureProvider` 与 `LocalFileProvider`：私有文件，显式系统 URI 授权，不提供任意路径或公开文件服务。
- `LocalReminderReceiver`：手机本机非精确闹钟通知，不依赖 BLE 或网关授权；实际触发时间受 Android 省电策略限制。

## 实测步骤（持板后）
1. 全新 Android 测试设备安装 debug APK，断 Wi-Fi/移动网络；蓝牙关闭时不能标记已连。仅在点击搜索后授予附近设备/可见通知所需权限；拒绝后仍可使用 RIO/任务/文件。
2. 微雪板打开 Connect 配对窗口；Android 系统选择设备并核对配对码。只有 GATT 订阅、应用 hello 和状态查询确认后标记已连。测试校时、实际电量（不可用则不展示）、找表/停止、测试通知。
3. 在表端新建实验记录；先确认 Android 通知点击打开相同 task_id。拍一张示波器照片，填写字段；留空应明确标为待核对。生成 PDF，实际预览并导出。更正单位生成 v2，v1 仍可打开；观察腕上版本回执。
4. 手机从文件/实验/提醒预填要点，在圆形示意中预览并确认。断蓝牙编辑、更新、排序、删除和设置到期；重连后仅传最新有效版本/删除 tombstone。读取断连卡片。
5. 逐项测试锁屏、权限撤回、重复任务 ID、进程回收、旧回执、网关会话过期、文件丢失、取消同步、旧绑定移除。对比本地和网关两路权限。撤销本地通知转发不能自动改走 HTTPS。
6. 实验报告校验中文字符、长备注分页、竖图 EXIF 方向、图片比例、版本来源与可用文件。固件运行时记录 BLE 连接稳定性、堆、PSRAM、RTC、真实响铃。
7. 分别拍摄四个入口、配对确认、实验、PDF、卡片预览和微雪圆屏的真实运行截图；窄屏/大字号/中文英文/减少动态效果均须验证。

## 已知边界
- 手机端本地草稿、报告、文件与提醒不需要电脑、模型、付费 API；目前不是完整的 Agent 执行端。多个远端任务、语音/字幕、模型、受限远端任务接口、媒体/来电、佩戴模式属于第二阶段，未把示例内容作为正式数据。
- 手表卡片及实验历史有固定容量。旧实验 ID 超出保留历史或设备拒绝时，手机保留待确认/失败，不标记成功。
- 手机/手表物理广播、密码配对、实际通知/声音、电池读数、传感器、真实相机、Android 后台限制与硬件寿命均须实体联调；未通过前不进入第二阶段验收。
- 本地 SDK fixture 使用独立测试签名，不能覆盖现有已签名安装。使用实际仓库 Gradle debug 签名或全新模拟器测试，不使用卸载正式 App 来强行绕过签名。

## 仓库原生 Gradle 构建
使用仓库固定 Gradle 8.9、AGP 8.7.3、JDK17 和 Android SDK 35。
```bash
gradle --no-daemon --console=plain assembleDebug assembleDebugAndroidTest
```
在全新/一次性模拟器中，安装同一次 Gradle 生成的 debug app 和 androidTest APK，并运行：
```bash
adb -s emulator-<port> shell am instrument -w org.rios.companion.test/org.rios.companion.LocalStoreInstrumentation
```
AndroidTest runner 创建隔离 SQLite 和文件目录。编译/签名成功只证明构建通过，不代表 instrumentation 已执行。

## 2026-12-31 原生界面框架仿真
隔离 Robolectric 4.15.1 / API35 native graphics 执行实际 MainActivity、四入口、实验表单、文件列表/文本预览、腕上卡片编辑/圆屏预览/确认及 SQLite 版本/重连队列测试：2 项通过。首次运行发现窗口 Decor 尚未创建时获取 InsetsController 的异常，已把该操作移到 setContentView 后并重新通过。
直接 Android 框架 PdfDocument 探针在此仿真运行时无法建立原生 PDF 文档，因此 PDF 相关运行项仍需真实 Android 模拟器或实体手机验证；不是通过伪造 PDF 来绕过。截图来自真实代码 View/Canvas 仿真绘制，不是物理设备截图或贴图。隔离仿真 harness 与截图随本次开发交付保存，正式 Gradle 依赖和应用签名配置未增加 Robolectric 依赖。
