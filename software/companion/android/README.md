# RiOS Android 伴侣

通过本人选择的私有 HTTPS 网关和一次性配对凭证，附加所选应用的通知元数据、媒体与来电状态。通知正文只能在手机上逐条确认；媒体及通话操作也必须经当前可见手机界面明确批准。

## 构建

Android SDK Platform 35、Build Tools 34.0.0、JDK 17、Gradle 8.9（AGP 8.7.3）：

    gradle --no-daemon assembleDebug
    bash test-lease.sh

CI 对 Android 源码变更执行实际 Gradle debug APK 构建和签名校验，不上传发布版或自动安装。APK 位于 app/build/outputs/apk/debug/app-debug.apk。Debug 签名不等于发布签名。

## 会话和后台行为

必须先在手机显式开始可见同步并获得相应系统权限。普通会话最多 15 分钟；明确开启自动续期的本次会话最多 6 小时，Android 自身可能提前结束。会话停止、过期、权限撤销、连接故障等状态可在手机上查看；下一次必须重新使用一次性凭证。不会持久保存会话密钥、自动开机运行或自动恢复已停止的会话。

Android 系统后台回收、实际 OPPO 配对、来电控制及通知延迟仍须真机验证；本地 APK 编译和租约测试不是实机验收。
