package org.rios.companion;

// Local, RAM-only status. No credentials, notification text or restart token is retained.
enum PhoneStopReason {
    NONE("未连接"),
    USER("已主动停止本地同步"),
    PAIR_FAILED("配对或证书校验失败"),
    BINDING_UNAVAILABLE("可信绑定尚未确认、已过期或被撤销"),
    DEVICE_BUSY("网关正在使用其他手机会话"),
    LEASE_EXPIRED("已达到授权时限"),
    PERMISSION("系统授权已撤销或通知不可见"),
    REVOKED("同步权限已撤销"),
    CERTIFICATE_CHANGED("证书校验失败，请核对 Gateway"),
    CONNECTION_LOST("网络连接中断，已停止同步"),
    OVERLOAD("通知队列已满，已停止同步"),
    RESULT_UNCONFIRMED("执行回执未确认，请在手机核实"),
    SYSTEM_TIMEOUT("Android 后台服务达到运行时限"),
    SYSTEM_STOP("Android 已结束同步服务"),
    SERVICE_UNAVAILABLE("无法开启可见同步服务"),
    REPAIR_REQUIRED("会话已失效，未自动恢复");
    final String text;
    PhoneStopReason(String text){this.text=text;}
    String display(){return text+" · 如需继续，请主动重新连接";}
}
