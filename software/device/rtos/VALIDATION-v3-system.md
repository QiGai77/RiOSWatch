# RiOS V3 system components

## 实现和验收边界
本轮保留原版 LVGL/FreeRTOS，增加实际设备端的独立系统路径，并接入 V3 Fitness UI（需要与 v3-health-gps 同时合并）。已在恢复后的临时编译环境实际运行六项 host fixture：有效/损坏 NVS 记录与已授权 GPS generation 切换 + RTC/语音/提醒两次、实体键条件逻辑、实际 OpenSSL P256 签名验收、AOD/计量/睡眠策略、传感器质量/权限校验，全部 PASS。host 仅使用实际 C++ core 与注入的传感器/HTTP fixture，不冒充真实 GNSS、PPG、I2S、RF 或电池测量。最终 ESP32-S3 V3 目标编译需要合并所有模块并另跑；本文件发布时不能用 V2 目标编译作为 V3 证据。

### 显示与功耗
- `RioRtosConfig.enable_power_policy` / `RioPowerConfig` 明确由本机选择启用，默认不改变 V2。实际 LVGL 顶层黑底最小时钟 AOD，分钟位移避免长期固定像素；Dim/AOD/Off 状态降亮度、长闲置熄屏、UI idle 轮询降至 60ms，实际触摸/键/IMU 唤醒、首触/首导航唤醒防误操作，Minus 保留急停。语音/审批/闹钟/计时提醒/手电筒保留亮屏。AOD 需要实际 AMOLED 驱动确认低亮度安全；Off 模式 panel_output 收到 awake=false 和 brightness=0。不是测得功耗优化结果。
- `RioSensorSample.power_valid, battery_mv, discharge_ma` 仅接受实际供电测量且未充电的正向电流测值。梯形积分 µWh/µAh，时间间隔 >5s 或无效值断点计数，不用估算值填补。可用 `power_report` 在 UI task bounded 情况每秒复制记录；统计 Active/Dim/AOD/Off 时间。先用校准电流计分别测屏幕/CPU/WiFi/TLS/I²S/传感器，才估计续航。
- ESP32 `rio_esp_sleep` 实际 light/deep sleep 调用仅显式本机确认、RTOS shutdown drained、语音/显示/DMA/存储以及 Wi-Fi/BLE 停止、已确认实际闹钟 deadline、无 OTA pending verify 时启用选定 RTC GPIO/timer wake；拒 USB/绑带/非 RTC IO；不猜测引脚，不自动停止用户任务。Deep sleep wake 重启；light sleep 仅供退出系统后的 board setup，V2 singleton app 不可自动重新初始化，board 必须有安全恢复流程。不是已完成可后台执行任务的自动 light/deep sleep。
- RTC 仍须物理 RTC/用户授权可信同步先设置系统 UTC，闹钟需要真实唤醒/声振驱动。不得伪造电量、心率、血氧。

### GNSS/健康
- `RioEspGnss` 使用真实 ESP-IDF UART1/2 RX driver，明确审查 pin、设备 baud、实际 receiver power callback；默认无 GPS 通电。绑定 owner-authorized Local GPS，运动会话请求 generation 变化时启动/停止并 reset parser；GPS worker 每 50ms bounded read，UI 只接受当前 source + generation。旧队列不能进入新/暂停会话。不读取用户位置，不后台上传。
- Sensor hub 使用实际 board 驱动 fresh timestamp（≤2s）、合法范围与质量 mask，PPG 必须明确 permission + 最小质量，不能把噪声/加速度推断成医学数据。IMU/PPG/PMIC 具体型号与 I²C bus 未定，仍须实际 BSP；计步/光学算法仅可接有校准、质量和来源的驱动。健康数据非医学用途。
- 独立 64 KiB `fitness` NVS 分区，6 KiB CRC 版本记录；只在显式 workout/history revision 改变保存。损坏、不可用时拒自动擦除或覆盖，UI 提示 error。默认不记录健康，真正数据保存在用户手表，使用合规 flash/NVS encryption 工艺才有静态机密性，默认 NVS 不是加密。

### Signed OTA
`rio_esp_ota_install` 只由明确本地 owner update mode 在独立 worker 调用。必须是实际可信 RTC、owner 配置 HTTPS origin + pinned CA、离线签名的本机 manufacturer ECDSA P256 key、精确已审查 board ID、本机批准、真实电量 ≥50%、服务静默。验证后只下载固定 `/releases/<board>/<build>/rios-esp32s3.bin`，禁 redirect/无任意 URL、限时/限长度、实际 SHA-256 与 ESP image format/project/version/secure_version 校验，只写 inactive OTA slot；中止/失败不切换 boot partition。成功返回 RebootPending，绝不自动重启。擦除 inactive slot 前重新确认可信时钟、服务静默及电量 ≥50%；下载分片、封装验证前和 boot slot 切换前仍要求电量有效且 ≥30%。共用的 finalize 顺序在 Host 上注入中断、损坏、封装错误、元数据不符和最后阶段低电量/切换失败；只有验证并通过最后门限才允许选择 boot slot。此为顺序/错误注入验证，尚非实际断电回滚实测。已安装 build 必须来自编译版本 `rio-<build>`；新版本号严格更大，secure_version 不降低。实际厂家签名密钥、CA 和固件未提供，默认无 OTA 更新。

Manifest 是固定 96 byte little-endian canonical binary：
- 0..7 magic `RIOOTA3\\0`
- 8..39 board ASCII（A–Z/a–z/0–9/_/-，零填充）
- 40..43 monotonic build, 44..47 exact image bytes, 48..51 secure_version
- 52..83 SHA-256 of final image, 84..95 reserved zeros
- Detached DER ECDSA P256 SHA-256 signature 8..80 bytes. Offline release key never stored on watch except pinned public key; never ask user to send private key in chat. Generate using `scripts/ota_manifest.py`, verify host fixtures. App version/project/secure_version must be compiled as matching production metadata.
- Arduino 3.3.11 bootloader rollback config supports pending verify; this module overrides weak `verifyRollbackLater` to **defer default immediate acceptance**. Local boot self-test confirms actual display/touch/keys/storage/RTC/network/UI worker. Until actual checks and explicit confirms, remain pending; next reset can rollback. Host injection independently rejects missing consent, each of the six health checks, unsupported rollback and failed platform calls. `rio_esp_ota_rollback` explicitly approved local rollback only if supported.
- Signed manifest authenticates firmware during authorized network update. This is not hardware secure boot or anti-tamper protection against physical reflash; production owner must decide eFuse Secure Boot V2 + flash encryption + anti-rollback provisioning, actual manufacturing keys and recovery workflow. No eFuse operation or flash occurred.

### Proposed 16MB partition table
Fresh provisioned layout, not OTA migration from V2. Two independent 4 MiB OTA slots (0x10000/0x410000), normal NVS 20 KiB, separate fitness NVS 64 KiB, FAT storage 0x7D0000 bytes, coredump 64 KiB. Physical app size max 4,194,304 bytes; build uses custom board partition and validates actual .bin length, not Arduino GUI's custom 16MB reported maximum. V2's 2,736,287 B linked image fits each slot with ~1.46MB margin, but actual **V3** image size depends on merged modules and must be measured. First installation/migration requires an explicit full reviewed board flashing workflow; do not apply old partition table blindly. No compile fixture may be flashed.

## Host verification
```
bash device/rtos/test-host.sh
```
Requires root src/services/rio_fitness.cpp and frozen include contract. Real physical board and real production TLS/update release still required.
