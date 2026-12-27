# 本地语音常驻与响应速度

本轮 0.1.0 增量把 faster-whisper / Piper 的**可选**常驻进程接入现有 HTTP 语音端点。不改固件，也不更换真实 Pi Durable。原有一次一进程模式继续兼容。

## 实测

Linux 云端 CPU，固定同一段 16 kHz 合成普通话（约 2.59 s），Whisper Small int8、Piper zh_CN-huayan-medium；真实已授权 localhost HTTP，每组五次，唯一请求 ID。仅本地推理，无云端调用。最大值不是有统计意义的 P95。

| 操作 | 一次一进程 P50 / 最大 | 常驻预热 P50 / 最大 | 中位数降低 |
| :--- | ---: | ---: | ---: |
| ASR | 5797.0 / 7821.2 ms | 2743.2 / 3704.9 ms | 52.7% |
| TTS | 1450.3 / 1494.3 ms | 439.6 / 523.1 ms | 69.7% |

- 两组每次转写均为“你好,这是一条本地语音测试”，固定句子词组全部通过。不能外推真实噪声、口音或腕上识别正确率。另运行两次随机合成回环，第一次识别正确（2.566 s 音频），第二次预热回环误识为“你好,这是一条本地与阴测室。”（2.659 s）。重复使用完全相同的固定音频是速度对比基准，不掩盖该音质/模型准确度问题。
- 两个常驻引擎预热总耗时 3020.4 ms。首次未预热请求仍包含模型装载；实际 CPU/GPU、网络和模型选型决定整体耗时。
- 相同 ASR 请求 ID 回放约 2 ms（已授权 Gateway 缓存），不是新音频推理时延。
- 真实旧/新样本见 [benchmark-results.json](voice-benchmark-results.json)。
- 测试没有调用用户真实账户、付费模型、手机号、麦克风或实体手表。

## 运行机制

固定本地模型路径、单个请求、有界二进制帧、25 秒时限、独立子进程、无 shell、不传 API key 与 proxy 凭据。常驻进程不保存音频或转写日志。进程崩溃、超限帧、超时及关闭时中断/回收子进程；失败请求不自动重试、不回退收费云服务，下一条独立请求可启动新的本地子进程。

设置 `RIO_ASR_RESIDENT=1`、`RIO_TTS_RESIDENT=1` 可各自启用；`RIO_VOICE_PREWARM=1` 启动时装载模型。Piper Python 入口由 `RIO_TTS_PYTHON` 指定。详见 [配置](../../gateway/LOCAL_VOICE.md)。

完整 Gateway 关闭会中断 resident IPC。当前腕上 HTTP 取消仍沿用已有 UI 过期结果隔离机制；不能声称正在运行的语音请求在用户松手时一定立即终止。下一阶段应做流式 ASR 首字、进一步提速和实物测试。

## 复现

```bash
python -m unittest -v gateway.test_voice_resident gateway.test_local_voice
python -m gateway.local_voice_smoke --language zh
python tests/benchmark_voice_local.py /path/to/synthetic-zh.wav --samples 5
```

最终全量软件回归 130/130 Python、8/8 Pi SDK、16/16 连接器通过；原生 UI/目标编译沿用上一轮相同固件源码的验收结果（25/25 CTest、8/8 RTOS host）。本轮未改固件。
