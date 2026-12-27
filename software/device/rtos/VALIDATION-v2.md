# RiOS ESP32-S3 / FreeRTOS BSP V2

## 实现

- 真实 ESP32-S3 Arduino 3.3.11 / ESP-IDF 设备接口，原 Native LVGL 9.4.0 / FreeRTOS worker 不变。
- `rio_board_bsp`: 三个实体键去抖、旋钮有序 Gray-code、短按/长按 PTT、减号取消（不会再启动录音），开机按住 Crown/BOOT 不触发动作；抬腕和摇晃仅基于新鲜有效加速度样本，校准/冷却，缺传感器不伪造。
- `rio_esp_board`: 参数化 GPIO，无默认引脚；拒绝 ESP32-S3 绑带、原生 USB、OPI Flash/PSRAM 区域等不合适 IO；标准 I²S 驱动建立实际 DMA RX/TX 声道、音量/静音缩放、传输超时/结束后释放；实际 NVS blob 持久化、CRC/版本验证、损坏拒绝自动覆盖；系统 RTC 只在 caller 证实时间可信后读取。
- UI task 独立接入 board RTC、设置、实际传感器、亮度和提醒输出；非 UI sensor/prefs worker 处理读取/保存；微弱或未配置驱动显示不可用；真实闹钟/倒计时音振由 board-specific 安全驱动回调输出；静音保留震动，DND 不遮蔽闹钟。闲置可屏幕熄灭，不自动深睡、不杀后台网络任务。
- 语音仍为用户主动 PTT：捕获 WAV -> 经认证 HTTPS ASR -> Agent plan -> TTS PCM；将 4096-byte 上限内回复按 UTF-8 字符边界/标点切分，每段不超过 183 字节，独立 TTS request ID 与 PCM SHA-256 校验；播放与字幕逐段同步，支持中止。不是全双工 ASR/字级实时同步。
- `rio_esp_ble`: 首次联网的显式本机物理确认后才启用 ESP-IDF network provisioning Security 1（X25519 + PoP + AES-CTR），128-bit 一次性随机 PoP 只交本机显示，2 分钟限时，失败/取消关闭，不自动覆盖已有 Wi-Fi，不开放任何 remote-control 或 Agent token 接口。须本机 UI 明确触发；BLE 尚未实机配对。
- 原版 RTOS V1 的 `std::atomic<uint32_t>::is_always_lock_free` 错误假设从构建中移除；真实 Xtensa GCC 14.2.0 报 static assertion failure，所有调用限定 thread/task context，并不要求 ISR-safe lock-free atomic。

## 真目标构建

实际官方 Arduino CLI 1.6.1、ESP32 Arduino Core **3.3.11**、Xtensa GCC **14.2.0**、ESP32-S3 SDK libraries 均下载自官方 release，按官方 package index SHA-256 逐个核验。本地离线安装的是实际选用 ESP32-S3 编译需要的工具与库，不是 shim。LVGL commit `c016f72d4c125098287be5e83c0f1abed4706ee5`。

FQBN:
```
esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc
```

真实完整目标编译+链接通过，独立快照为 GitHub 3208230 native source + Daily Apps 增量 + BSP V2：

- Flash: 2,722,311 / 3,145,728 bytes (86%)
- 静态 RAM: 156,768 / 327,680 bytes (47%)
- linker 为 SDK 自带 `_floatdidf.o` 提示 GNU-stack note 缺失，仍 exit 0；不是应用源码错误。
- ELF 符号检查实际存在 `rio_rtos_start`、`rio_voice_worker_poll`、`rio_esp_prefs_save`、`rio_board_conditioner_poll`、`rio_esp_ble_begin`、`network_prov_mgr_start_provisioning`、`rio_esp_i2s_create`、`i2s_channel_read` 等。
- 仅编译夹具，不在设备烧录，不使用伪造 GPIO；不发布 .bin，避免误刷。实际硬件尚未选定；实际 TLS/蓝牙/I²S/电源/DMA/续航未测。集成其他代理文件后应重新真实目标编译。

运行：
```bash
bash test-host.sh
RIO_LVGL_DIR=/path/to/pinned/lvgl ARDUINO_CLI=/path/to/arduino-cli \
  ARDUINO_CLI_CONFIG=/path/to/arduino-cli.yaml \
  bash build-rtos.sh /path/to/RiOS-Watch /path/to/compile-output
```

`runtime-test.txt` 记录实际 host fixture：UI 唯一所有者、真实 C++ runtime/voice 核心、注入 ASR/plan/PCM 响应、分段 TTS/字幕、独立请求 id、CRC 设置读取/损坏拒绝写入、RTC callback、panel/alert callback、停止/压力队列、传感器有效标记、协作关闭、按键/旋钮/抬腕行为。注入型测试，不等于实际 provider 或 physical board 的运行。

## 硬件适配与安全边界

必须在 PCB / AMOLED / FPC / PMIC / IMU / MEMS mic / amplifier 真实型号确定后，编写板级初始化和驱动，不能用编译夹具替代。先验证供电、SPI/QSPI LCD init 与 DMA / RGB565 字节序、touch 坐标、I²S slot/mic word 数据、功放上电顺序、按键绑带电阻、IMU 中断、电量计、电池热安全。

- `RioEspInputs` 设置**经审查的**明确引脚，crown 与 GPIO0 boot strap 分离，另设编程测试点。输入任务 3–10ms 轮询；`actual_motion` 仅在实际新读数时传入，否则 nullptr，每 20–50ms 产生一个新有效 IMU 样本。校准 raise axis/sign 后才启用；不可使用随机数模拟健康读数。
- `RioEspI2sConfig` 需 6 个不同且可用 IO：mic BCLK/WS/DATA、amp BCLK/WS/DATA。I2S0 capture，I2S1 playback；实际 mic signed 32-bit PCM word 的有效位由板级资料确认并试测 `mic_shift`；16-bit mono TTS 两通道复制。关闭 speaker 必须保证 amp mute/off 可靠，无未完成 DMA 引用。
- `RioDeviceConfig::driver_ctx` 与 panel/touch/volume 共用；实际 board context 可包含 `RioEspI2s*` 并通过自定义 volume callback 转发 `rio_esp_i2s_volume(volume,muted,board->sound)`；不可把 sound pointer 直接当面板 context。音频与提醒输出需要共享功放的互斥/所有权，避免并发抢占。所有回调有限超时、不得递归 LVGL。
- `RioEspClockConfig::trusted_time`: 板级 RTC / 用户选择可信同步源成功后才 true；先实际设置系统 UTC，再启动 TLS。时区由明确 owner 设置，不自动发定位。
- `RioRtosConfig::board_ctx` 为共享 board context；RTC、NVS、panel_output、alert_output 通过各自 wrapper 提供。NVS 使用唯一 key、20-byte daily record；默认 ESP32 NVS **不等同于加密存储**。失败不擦除整个 NVS。保存与传感器读取不能抢占 LVGL。
- BLE 配网应在**网关启动前**由本机长按+本地确认入口调用 `rio_esp_ble_begin`，将随机 service name/PoP 仅显示在圆屏，不打印、不发云；在 setup task 中周期 poll，取消关闭。已联网或已有凭据时拒绝初次配网；需另行明确的用户重置流程。完成后使用 `rio_esp_ble_take_wifi` 只读到本机短暂缓冲，再传给既有 gateway config 并清除数组，不记录、不在文档/代码写死 SSID/密码；HTTPS CA/token 独立本机可信配置。Espressif provisioning 存储 STA 参数按实际 SDK 安全配置；请使用适当 NVS encryption/flash encryption 工艺。没有 BLE 电脑/手机控制功能，尤其不能用配网就自动获得设备访问权。
- 硬件不存在的功能明确显示 unavailable。计步/心率/血氧仅接受实际有来源、有质量判定的读数，不是医疗级设备。软件未实现独立睡眠/低功耗 BLE 后台/实际 OTA，以及电池 SoC 算法、精确光学健康算法。
