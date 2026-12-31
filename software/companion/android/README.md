# RiOS Android 伴侣

通过本人选择的私有 HTTPS 网关和一次性配对凭证，附加所选应用的通知元数据、媒体与来电状态。通知正文只能在手机上逐条确认；媒体及通话操作也必须经当前可见手机界面明确批准。

## 构建

Android SDK Platform 35、Build Tools 34.0.0、JDK 17、Gradle 8.9（AGP 8.7.3）：

    gradle --no-daemon assembleDebug
    bash test-lease.sh

CI 对 Android 源码变更执行实际 Gradle debug APK 构建和签名校验，不上传发布版或自动安装。APK 位于 app/build/outputs/apk/debug/app-debug.apk。Debug 签名不等于发布签名。

## 会话和后台行为

必须先在手机显式开始可见同步并获得相应系统权限。普通会话最多 15 分钟；明确开启自动续期的本次会话最多 6 小时，Android 自身可能提前结束。会话内的短暂网络故障采用 1/2/4/8 秒有界探测；仅在原会话和租约有效时继续。重连先核验会话、更新当前媒体/通话与通知元数据、核对回执，再允许控件操作。停止、租约过期、撤销或证书错误不再自动恢复；下一次可使用一次性凭证，或在主人确认过可信绑定后主动点击一键恢复。不会持久保存会话密钥、自动开机运行或自动恢复已停止的会话。

可信绑定默认关闭。Gateway 启用 `--trusted-device-binding` 后，首次配对时勾选“记住该网关”，主人在电脑核验设备指纹并确认。完整启动、确认、恢复与撤销说明见[手机连接](../../docs/PHONE-LINK.md)。

Android 系统后台回收、实际 OPPO 配对、来电控制及通知延迟仍须真机验证；本地 APK 编译和租约测试不是实机验收。

Native concept design: [LIQUID-GLASS-DESIGN.md](LIQUID-GLASS-DESIGN.md).
