> 当前唯一硬件目标为 [微雪 ESP32-S3-Touch-LCD-1.46](../boards/waveshare_146/README.md)，真实 BSP 入口为 rio_waveshare_146.cpp。下文旧 R 系列板卡的说明仅为历史记录，不适用于新板。编译成功不代表实机通过。

# RiOS FreeRTOS Runtime · ESP32-S3 integration

本模块基于 RiOS-Watch 原生 LVGL 9.4。当前软件唯一维护的 ESP32-S3 编译入口，链接实际 FreeRTOS runtime 与应用。

**不是另起一个 UI，也不是把网页跑进手表。** Arduino-ESP32 的底层本来使用 FreeRTOS；此前已有独立网络 worker，本次把腕端执行路径明确为一个 LVGL 所有者任务 + 网络、音频 Agent、传感器任务，并做了输入队列、状态邮箱和停止机制。

| 任务 | 核心 | 优先级 | 预算（ESP-IDF bytes） | 职责 |
|---|---:|---:|---:|---|
| rio-ui | 1 | 4 | 8192 | 唯一 LVGL/应用状态拥有者，10ms 周期，GPIO/滚轮输入消费、任务/语音反馈刷新 |
| rio-https | 0 | 2 | 12288 | Wi-Fi/TLS 网关同步，审批及任务、附件/服务元数据 |
| rio-chat | 0 | 2 | 12288 | 独立模型请求和本地取消边界，不阻塞任务轮询 |
| rio-voice | 0 | 3 | 16384 | 实际 PTT capture→ASR→agent plan→TTS 核心；I²S BSP 回调，TLS 阻塞不占 UI |
| rio-sensor | 1 | 1 | 3072 | 可选 1s 电量/唤醒输入，最新值 mailbox |

网络任务优先级较低，不替代 ESP-IDF 的 Wi-Fi 系统任务。双核运行和栈以 [ESP-IDF FreeRTOS API](https://docs.espressif.com/projects/esp-idf/en/v5.1/esp32s3/api-reference/system/freertos_idf.html) 为依据。真实栈/堆占用、高水位、I²S DMA、RF、续航和调度延迟仍需开发板测量；表中是配置预算，不是测量值。

## 线程边界

- 唯一 UI 任务创建 LVGL，调用 `rio_device_poll`、`rio_esp_gateway_poll`、`rio_app_*`。其它任务绝不直接调用 LVGL。
- 固定长度 24 项输入队列；UI 每 tick 最多消费 8 项。队列满则明确记录丢包计数，PTT 采用最新状态锁存而非会丢失的释放事件；停止/唤醒另有 latch。GPIO/IMU ISR 由板级驱动先去抖再在普通任务中调用 `rio_rtos_post`。
- 语音 worker 持有实际声道生命周期与 HTTP 请求。事件在 worker 中深复制到单项 mailbox，UI 校验本地 epoch、remote epoch 和 turn ID 后才应用。断连/换代撤销旧对话。不会把指针指向临时响应字符串。
- 保留既有 Gateway 的任务和精确审批通道，并给语音提供 UI-owned hook；按键 stop 当前语音时优先停止该对话，不批量取消后台任务。无有效网关或音频 BSP 即明确不可用。
- 非阻塞 UI 的前提是显示 flush/wait 和 touch 驱动满足原生 port 合约；I²S BSP 的 read/write 必须设置合理超时并保证安全取消。框架不假设屏幕和麦克风引脚。
- `rio_rtos_shutdown()` 合作退出；等待 stats.drained 才允许关闭硬件或释放外部缓冲。初始化单例，失败需安全重启，不支持一键重复 init 或在语音/TLS 尚未排空时释放内存。

## 接入现有工程

1. 使用本目录的 `firmware/` 作为唯一 RTOS 源入口。脚本统一纳入 `include/`、`src/`、`assets/` 与 `device/rio_device_port.cpp`，无需手工复制到历史目录。
2. 使用真实板级驱动配置 `RioDeviceConfig`。初始化 PMIC/LCD/touch/I²S、分配合法 DMA buffers；不得把 compile-only fixture 刷进真实手表。
3. 通过用户授权的 Wi-Fi + 可信 HTTPS 网关配置 `RioEspGatewayConfig`。语音搬运缓存通过 checkpoint 内的 `rio_voice_esp_allocate` 显式 PSRAM 分配（完整播放模式约 2.2 MB，另有工作区），并配置实际录音/播放 BSP。无凭据不启动网络。
4. `rio_rtos_start(cfg)` 后查询 stats.initialized；BSP 输入任务调用 post；传统 Arduino loop 不再直接调用 LVGL 或网关 poll。
5. 现有 RiOS Connect 本地服务仍是独立协议。手表与真实 PC/Android 连接需要经已授权 Gateway/Connect API 对接；此模块**没有宣称已实现实际远程终端的腕端控制或完整文件查看器**。资源管理器与文档页转换另有独立模块。

### 语音网络取消边界

语音 worker 使用同一固定 HTTPS 网关、CA 和主机名校验，不再调用阻塞等待整个 POST 响应头的 `HTTPClient::POST`。响应使用有限 HTTP/1.x 解析：8 KiB 总响应头、512 字节行、唯一 `Content-Length`，拒绝重定向、压缩和 Transfer-Encoding；TTS 仍校验内容与 SHA-256。等候数据时每 5 ms 检查取消，30/45 秒服务总期限不变；TLS 连接/握手、单次写入仍分别受底层超时限制，取消不代表撤销已抵达网关的请求。`voice_http_host.cpp` 注入分段响应、无响应和断线验证解析与取消，不代表真机取消延迟测试。
## 验证

```bash
bash test-host.sh
```

实际 C++ runtime 编译并运行，主机 std::thread/队列 shim 模拟 API；调用真实 RioVoice core 和注入的 ASR/plan fixture。断言唯一 UI owner、拥堵输入队列下安全取消、PTT 收尾、语音网络阻塞期间 UI 继续刷新、传感器 mailbox、合作退出后 drained。**这是 host 调度合同测试，不是 FreeRTOS kernel 模拟器，不是 ESP32 目标编译或真机测量。**

唯一维护的编译目标为 **ESP32-S3 compile-only**。安装 Arduino CLI、ESP32 Arduino core 3.3.11、Python 3、Git，将 LVGL 固定 checkout 放至 `software/third_party/lvgl`，从软件目录运行（先安装构建期压缩依赖，不改变固件解码器）：

```bash
python -m pip install -r requirements-target.txt
bash device/rtos/build-rtos.sh . build-rtos
```

Windows PowerShell 在同一软件目录运行 `.\scripts\build_esp32s3.ps1`。两个入口调用同一份 Python staging/compile/certify 实现，使用 16 MiB flash、QIO、OPI PSRAM、4 MiB custom OTA slots。输出的镜像不是可刷固件；默认 setup 不启动驱动或 mock runtime。历史 `device/esp32s3_compile_only` 不再作为构建入口。

该脚本只复制、编译，不下载、烧录或变更原工程；原 LVGL 必须是固定 9.4.0 commit。每次编译创建独立 run 目录；成功后才生成 target-build-evidence.json，包含完整实际输入 SHA-256、工具链和二进制 SHA-256。旧 target-source-hashes.json 是历史快照，不可代替当前编译证明。目标编译并通过后再测每个任务栈的 high-water mark、Wi-Fi TLS 延迟、CPU idle 与功耗、音频 I²S、实际 display DMA，并连接真实设备。

生产板身份与阻断条件见 [R31/R29/R32 板件配置](../boards/waveshare_146/README.md)。本轮仍无真机测试和生产放行。

来源：RiOS-Watch / Oriole MIT，原有 LVGL 和 Arduino/ESP-IDF 各自许可证。整合保留原版权来源。
