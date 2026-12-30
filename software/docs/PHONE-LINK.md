# 手机连接与恢复（0.3.1 软件验证）
## 调用链
- 配对：MainActivity → PhoneSession → PhoneTransport → phone_http → PhoneLink.pair。原一次性配对字段不变，服务端新增可选 reconnect_version=1 响应。
- 短暂断线：PhoneSession.poll / 传输失败 → TransportFailure → ReconnectPolicy → 原会话 GET /v1/phone/commands 探测。只在仍有效的可见会话内按 1/2/4/8 秒退避（25 秒恢复窗口、明确租约上限、网络可用回调可提前探测但不绕过 Retry-After）。认证拒绝、证书异常、用户停止、权限撤销均不自动建立新会话。
- 控制：手表 request → commands → 手机可见确认 → claim → 手机操作 → result。丢失 claim 时不执行；丢失 result 时只查询同一 ID 和摘要，若仍 claimed 只重报已观察到的回执，绝不重报操作。
## 新旧协议
- `GET /v1/phone/commands/<id>/status` 要求当前手机 bearer、session 和唯一 X-RIO-Command-Digest；只返回命令状态，不认领、不执行。
- `POST /v1/phone/event` 的 `notice_sync` 接收最多16个本会话曾观察到的 {id,package} 元数据。只查询这些已有键的实际存活情况，不枚举历史通知正文；已删除、过期、淘汰的相同ID不能复现。选中内容不因重复元数据被覆盖，删除优先。服务端每会话记忆最多4096个通知标识。
- 旧网关不返回 reconnect_version，可原样临时配对和短时探测；降级仅重报已知的精确删除，不能用新协议恢复不确定回执，不重发正文/操作。
- 错误分类只保留枚举、HTTP状态与有限重试提示；不输出令牌、正文或响应原文。
## 测试
`bash companion/android/test-lease.sh` 验证单调租约、1000个虚拟短断线窗口、终止和限流；`python -m unittest gateway.test_phone_link` 验证真实本机HTTP的续期/短断线/撤销、通知去重和回执。模拟窗口不是实际 Android 断网时延或成功率。Android SDK 35 编译、CI APK 和实体设备测试分别记录。尚未实现跨 Gateway 重启的持久可信绑定和一键重配对，不能把本轮会话内自动恢复当作长期绑定。
