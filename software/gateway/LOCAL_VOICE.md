# 本地语音（RiOS 0.1.0）

手表语音协议不变：ESP32 上传短 PCM16 WAV；Gateway 将语音转成文字交给 Agent；Agent 的答复通过本地合成转为 24 kHz 单声道 PCM16/WAV。Agent 可以使用 Pi/Codex/DeepSeek；语音不借用聊天订阅额度，也不共享模型登录密钥。

音频默认 **disabled**，必须由设备所有者显式配置 ASR / TTS。选中本地引擎后，即使本地文件损坏、模型不可用或超时，也不会偷偷改用收费 API；保留 `deepseek` 可选兼容模式，但需分别明确选择。两项可以独立配置。

| 组件 | 配置值 | 用途 |
|---|---|---|
| ASR | `faster-whisper` | 本地预加载的 CTranslate2 Whisper 模型，CPU int8 / GPU float16 |
| ASR | `whispercpp` | 已安装的 whisper-cli 和本地 GGML 模型文件 |
| TTS | `piper` | 已安装的 Piper 和本地 ONNX+JSON 声音模型，espeak/text 音素类型 |
| TTS | `espeak` | 本地 espeak-ng，普通话 `cmn`，音质偏机械但不需要神经模型 |
| 两项 | `disabled` | 禁用，缺配置时的安全默认值 |
| 两项 | `deepseek` | 显式授权的既有 API 路线，计入模型供应商调用额度 |

## 安装与预置（手动，非网关运行时）

1. 在可信环境安装语音引擎。以 Python 虚拟环境为例：
   `python -m venv .venv`，进入虚拟环境后
   `python -m pip install faster-whisper==1.2.1 piper-tts==1.9.2`。
   whisper.cpp 也可直接安装官方构建的 `whisper-cli`。
2. 从官方来源预先下载模型。faster-whisper 选一个支持多语言的本地模型目录，例如 [Systran/faster-whisper-base](https://huggingface.co/Systran/faster-whisper-base) 或 [Systran/faster-whisper-small](https://huggingface.co/Systran/faster-whisper-small)。至少应存在实际的 `model.bin`、`config.json`、`tokenizer.json`；不要只填写 Hub 模型名称。Tiny 可用于调试但中文同音字易错，正式识别更推荐 base/small。
3. Piper 声音可用 [zh_CN-huayan-medium](https://huggingface.co/rhasspy/piper-voices/tree/main/zh/zh_CN/huayan/medium)，预置同名 `.onnx` 和 `.onnx.json` 两个文件。当前仅允许 espeak/text 音素类型，防止额外 G2P 模型自动下载。其他 Piper 声音若依赖额外下载，会在配置阶段拒绝；可使用 espeak-ng 作为离线替代。请遵守所选模型卡的许可证。RiOS 不随仓库分发第三方模型/二进制。

参考：[faster-whisper](https://github.com/SYSTRAN/faster-whisper)、[whisper.cpp CLI](https://github.com/ggml-org/whisper.cpp/tree/master/examples/cli)、[Piper CLI](https://github.com/OHF-Voice/piper1-gpl/blob/main/docs/CLI.md)。

## 启动配置

Linux/macOS：在交互终端先配置路径，再按原有 Gateway 启动方式运行。

```sh
export RIO_ASR_PROVIDER=faster-whisper
export RIO_ASR_BIN=/absolute/path/.venv/bin/python
export RIO_ASR_MODEL=/absolute/path/faster-whisper-base
export RIO_ASR_LANGUAGE=zh
export RIO_ASR_DEVICE=cpu
export RIO_TTS_PROVIDER=piper
export RIO_TTS_BIN=/absolute/path/.venv/bin/piper
export RIO_TTS_MODEL=/absolute/path/zh_CN-huayan-medium.onnx
```

Windows PowerShell（路径为实际预置位置，不要把模型塞进固件）：

```powershell
$env:RIO_ASR_PROVIDER = "faster-whisper"
$env:RIO_ASR_BIN = "D:\RiOS-voice\.venv\Scripts\python.exe"
$env:RIO_ASR_MODEL = "D:\RiOS-voice\faster-whisper-base"
$env:RIO_ASR_LANGUAGE = "zh"
$env:RIO_ASR_DEVICE = "cpu"
$env:RIO_TTS_PROVIDER = "piper"
$env:RIO_TTS_BIN = "D:\RiOS-voice\.venv\Scripts\piper.exe"
$env:RIO_TTS_MODEL = "D:\RiOS-voice\zh_CN-huayan-medium.onnx"
```

### 可选常驻低延迟模式（推荐可信电脑/私有网关）

```sh
export RIO_ASR_RESIDENT=1
export RIO_TTS_RESIDENT=1
export RIO_TTS_PYTHON=/absolute/path/.venv/bin/python
export RIO_VOICE_PREWARM=1
```

Windows 使用对应的 `$env:` 设置；Python 入口指向安装 Piper 的虚拟环境。ASR 常驻仅支持 faster-whisper，TTS 常驻仅支持 Piper；两个选项默认关闭，可单独选择。预热会在网关启动时加载所选引擎，首次启动多花时间但无需每次重载模型。无预热时首次请求依旧是冷启动。具体性能和真实回环见 [常驻语音验收](../docs/0.1.0/VOICE-LATENCY.md)。

其他配置：

- `RIO_ASR_PROVIDER=whispercpp`：`RIO_ASR_BIN` 为 whisper-cli，`RIO_ASR_MODEL` 指定实际 GGML 模型文件；语言 `zh`、`en`、`auto` 可选；`RIO_ASR_DEVICE` 仅用于 faster-whisper，whisper.cpp 根据本机编译配置运行。
- `RIO_TTS_PROVIDER=espeak`：`RIO_TTS_BIN` 为 espeak-ng，`RIO_TTS_VOICE=cmn`。可选 `RIO_TTS_TIDE_VOICE`。
- Piper 可选 `RIO_TTS_TIDE_MODEL`；若未选，手表的 stella/tide 两个声音 ID 都指向同一本地预置声音。名称沿用协议，不代表本地模型模仿供应商的商业音色。
- `RIO_ASR_PROVIDER=deepseek` 和/或 `RIO_TTS_PROVIDER=deepseek` 才启用原有 API 语音；必须另外配置有效供应商 key。设置一种不会自动启用另一种。

## 验收与约束

```sh
cd gateway
python -m unittest -v test_local_voice
python local_voice_smoke.py --language zh
```

第一个测试无需下载模型，验证合法 WAV、采样率、PCM、HTTP 真实回环、鉴权、会话 ID、缓存防重复运行和错误时不降级到付费 API。第二个测试运行实际本地引擎，用固定句子合成再识别；返回耗时、音频参数和识别文本。词组检查不通过表示识别准确度尚未达到该 fixture，而不是虚构成功。

- 用户的密钥、代理变量和 Agent 凭证不传给语音子进程；引擎参数采用 argv，语音文本从 stdin 传入，禁止 shell 拼接。使用固定临时目录，读出有限大小结果，退出时清理；不记录原始语音/子进程错误详情。
- SDK 使用本地模型路径和离线配置；Piper 只接受自包含音素类型。启动前由所有者准备依赖。**本地引擎不是应用 sandbox**：只安装可信二进制和模型；若要强制无网络访问，可在部署时添加 OS 网络隔离策略。临时目录清理不是加密擦除。
- PCM/WAV 输入限制 15 秒、16/24 kHz、单声道、16bit；输出不超过 45 秒、24 kHz。原有 API 授权及校验头、请求重放控制继续有效。
- 每个引擎调用上限 25 秒，默认短命子进程；可选常驻则复用已装载的模型，并使用有界 IPC 和超时/关闭回收。均不占用手表 UI 任务；大模型冷启动需在真实 PC 测试。固件语音 worker 的读取超时针对 ASR/TTS 提升为 30 秒、plan 为 45 秒；Arduino HTTPClient 等待响应头期间无法立即中断，但取消会在发送前、响应后及流读取中检查，UI 保持可操作。服务端本地子进程可能直到完成/超时才退出。
- 电脑/云端运行 ASR/TTS。ESP32 保留录音、播放与网络客户端，本版本未在 MCU 上部署完整语音模型。

### 实际本地引擎回环（Linux CPU，2026-12-27）

使用 faster-whisper 1.2.1 / CTranslate2 4.9.5（CPU int8）和 Piper 1.9.2 / ONNX Runtime 1.32.0。HTTP 端点实测，每次加载本地模型，TTS 输出再送入 ASR，已使用明确的本地配置；没有对话模型调用或云端语音调用。

| 模型 | TTS 耗时 | ASR 耗时 | 实际转写 | 词组验收 |
|---|---:|---:|---|---|
| Whisper multilingual tiny + Piper en_US-lessac-low | 1.664 s | 1.953 s | Hello RIOUS, this is a local voice test. | 通过（local voice test） |
| Whisper multilingual tiny + Piper zh_CN-huayan-medium | 1.072 s | 1.469 s | 你好这是一条本地鱼银测试 | 未通过 |
| Whisper multilingual base + Piper zh_CN-huayan-medium | 1.357 s | 2.517 s | 你好这是一条本地与音测试 | 未通过 |
| Whisper multilingual small + Piper zh_CN-huayan-medium | 0.965 s | 5.345 s | 你好,这是一条本地语音测试 | 通过（语音测试） |

small 产生 131562 B、2.74 s 的 24 kHz PCM16 单声道 WAV。中文建议从 small 开始；tiny/base 更快但此单句有同音字错误。以上仅为合成句子回环，不代表真实手腕麦克风、多人/噪音环境的识别率，也不证明 ESP32 硬件已验证。
