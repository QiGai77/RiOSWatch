# 本地时钟、提醒及设置验收

本版保持原 LVGL/M3E 界面和 Agent/任务契约不变。新增真实本地软件功能，尚未烧录或驱动 PCB、RTC、喇叭、振动马达、唤醒电路。

- 普通宿主启动取系统 UTC 与本地时区偏移，Clock／Calendar／World clock 共享一个 civil snapshot；之后以真实单调 elapsed 推进。合法时间同步用 `rio_app_set_utc_time(UTC秒,时区偏移分钟)`。样机 BSP 尚须提供真实 RTC/SNTP。原 `rio_app_set_clock(hhmm,date)` 保留旧式仅时间输入，无法推断实际日期及时区，因此不会伪造 Calendar/World clock 数据。
- Timer、Stopwatch 与本地钟各有独立毫秒累计，暂停保留部分秒、恢复继续、重置归零。离开对应页面继续运行。计时到零/日闹钟到时触发**全局软件提醒窗口**，可点击 Dismiss；两个同时到达依次单独确认。日闹钟记录已触发本地日，确认后不在同一日反复触发，次日自动重新具备资格。**无实际响铃、震动、RTC深睡唤醒实现。**
- 设置保存为显式 `--settings /自己选择/rios.settings`（宿主 CLI 和 X11入口均支持）。默认不读取、不写入用户配置目录。正常退出时将音量/静音/每日闹钟开关和分钟写到同目录独立0600临时文件，fsync后原子rename；损坏格式拒绝读取/覆盖、非普通文件拒绝。尚未做 MCU NVS，进程异常退出不承诺保存；正常秒表、运行计时器不跨重启保存。
- 新增 `tests/local_time_flow.txt` 从宿主真实入口通过仅demo开放的UTC注入检验跨午夜、日期、日闹钟、独立计时、后台、确认；`tests/settings_restart.sh` 用临时文件启动两个真实独立的非demo宿主进程，确认重启恢复，拒绝并保留损坏文件。
- 使用 `TZ=Asia/Shanghai build-host/rios_watch --interactive` 读取当前宿主真实时间。Demo使用明确标记的固定2026-12-26 10:24时间样例，真实模式不注入任务。
- 本独立改动最初未交叉编译；随后整合版已通过 ESP32-S3 compile-only 编译与链接；X11源码入口已沿用统一时间/保存模块，当前隔离环境缺X11开发头文件，未在它重新执行窗口测试。全部MCU UI/RTC/物理输入/提醒音仍需通过最终整合及实机验收。

