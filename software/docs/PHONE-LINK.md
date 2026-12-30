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
`bash companion/android/test-lease.sh` 验证单调租约、1000个虚拟短断线窗口、终止和限流；`python -m unittest gateway.test_phone_link` 验证真实本机HTTP的续期/短断线/撤销、通知去重和回执。模拟窗口不是实际 Android 断网时延或成功率。Android SDK 35 编译、CI APK 和实体设备测试分别记录。持久可信绑定另有独立的本机 HTTP/P-256 协议测试；尚未进行 Android Keystore 实机验证。

## 可选可信绑定（区别于短断线）
默认仍使用一次性配对。若希望电脑重启后无需重复输入配对码：

1. 主人按原方式在私有 HTTPS 网关启动时增加 `--trusted-device-binding`（Agent v2 同时使用 `--phone`），使用相同工作区和证书。
2. Android 首次正常配对前勾选“记住该网关”。手机 Android Keystore 生成不可导出的 P-256 密钥。保存的仅是网关地址、证书指纹、公开设备标识和授权范围。没有保存会话令牌或配对码。
3. 在电脑的 `software` 目录运行以下命令。沿用启动 Gateway 的 `RIO_GATEWAY_TOKEN` 环境变量，并用原信任 CA PEM 验证 HTTPS。先 list，核对手机显示的完整 64 位设备标识以及授权范围，再 confirm：

   ```text
   python -m gateway.phone_devices_cli --endpoint https://192.168.1.10:8765 --ca owner-ca.pem list
   python -m gateway.phone_devices_cli --endpoint https://192.168.1.10:8765 --ca owner-ca.pem confirm <完整设备ID>
   ```

4. 手机按“暂停”结束租约，绑定保留；下次点击“一键恢复已记住的同步”。仅原来批准的范围与当前 Android 权限的交集可启用。服务器用一次性 60 秒挑战核验 P-256 签名，重新发放独立的短期会话，旧会话与待批准操作失效。
5. 点击“移除可信绑定”结束会话，签名请求撤销并删除本机密钥；若 Gateway 未确认（例如离线），立即在主人电脑执行下列命令。服务器只保留单一可信设备记录，待确认5分钟，确认后最多30天，不允许新设备覆盖有效绑定。

   ```text
   python -m gateway.phone_devices_cli --endpoint https://192.168.1.10:8765 --ca owner-ca.pem revoke <完整设备ID>
   ```

绑定 DB 位于 Gateway 私有工作区的 `personal/phone-devices.sqlite3`。服务只保存公钥、范围、状态和生命周期元数据，不存储通知内容、手机会话 bearer 或配对码。停用该开关不会自动删除旧绑定；需要永久撤销时先执行 revoke。不同 Gateway、证书改变、设备卸载、密钥丢失或绑定过期时，须重新由主人配对确认。不会自动启动服务、自动批准命令或扩展范围。

本地验证：`python -m unittest gateway.test_phone_devices`（P-256 签名、主人确认、重启持久性、范围交集、挑战重放/超时、撤销、旧会话作废、旧客户端兼容）。此处不是手机或手表实机验收。
