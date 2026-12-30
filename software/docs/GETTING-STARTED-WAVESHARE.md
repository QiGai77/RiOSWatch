# RiOS Watch｜微雪 1.46 从开箱到使用

> **先看状态（2026-12-30）**：RiOS 已有可编译的 ESP32-S3 板级实现和原生 LVGL 软件，但尚未烧录实体开发板完成首次点亮。当前构建证据明确标记 `compile-only`、`flashable: false`，不是对外发布的可直接烧录固件。本指南让你现在就能准备主机、体验软件、备份板子及生成私人配置，并说明第一块板的带板联调和后续正式烧录流程。不要把编译成功当成真机验收。

阅读顺序：[选板与开箱](#1-买什么板子) → [电脑准备](#2-电脑准备与无板体验) → [编译与烧录](#3-编译备份和烧录) → [接入网关与模型](#4-让-rios-接入真实-agent) → [首次使用](#5-首次使用和操作) → [功能手册](#6-所有腕端功能) → [故障排查](#7-排查和恢复)。

## 1. 买什么板子

唯一支持的目标是 **Waveshare ESP32-S3-Touch-LCD-1.46**（整块圆形触摸开发板，不是单独裸屏，也不是 1.28/1.47/1.85 英寸等其他型号）。有无外壳版本请核对商品页的实际板号和配件。官方资料：[硬件说明](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46) · [官方固件恢复](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46/Firmware-Flashing) · [FAQ](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46/FAQ)。

| 硬件 | 用处 |
| --- | --- |
| ESP32-S3R8，双核 MCU，16 MB Flash / 8 MB PSRAM | FreeRTOS、原生 LVGL、网络、缓冲区；不在 MCU 上跑完整大模型 |
| 1.46 英寸 412 × 412 IPS，SPD2010 显示及电容触摸 | 圆屏 UI 和触控；不是 AMOLED |
| 2.4 GHz Wi-Fi、BLE | 实时网关走 Wi-Fi/HTTPS；BLE 硬件不等于已实现腕端 BLE 中继 |
| I²S 麦克风、PCM5101 音频路径 | 按住说话、播报；音质和麦克风实际仍待测 |
| QMI8658 六轴、PCF85063 系列 RTC、TF 卡槽 | 水平仪、RTC 与本地媒体（后两项增强见 PR #5） |
| USB-C、BOOT、PWR、电池接口 | USB 供电与编程、按键；电池需核对官方接口和极性 |

准备一条可传数据的 USB-C 线、一台电脑及 2.4 GHz 私有 Wi-Fi。首次点亮用 USB 供电，不必购买电池或焊接。TF 卡、外壳、兼容电池按需要另选。板上没有已接入的心率/血氧传感器、GPS、实体表冠、独立振动马达或摄像头；不要按宣传概念图购买额外硬件，也不要将未知电池直接接入。

## 2. 电脑准备与无板体验

Windows 推荐 WSL 2 Ubuntu（开发与测试），USB 识别/备份最终使用 Windows 原生工具；也可使用 Linux。Git、Python 3.12、Node ≥22.19（CI 使用 24.24.0）、Arduino CLI 1.6.1、ESP32 Arduino Core 3.3.11。先安装 [Git](https://git-scm.com/downloads)、[Python](https://www.python.org/downloads/)、[Node.js](https://nodejs.org/en/download)、[Arduino CLI](https://arduino.github.io/arduino-cli/)；Ubuntu 中也可以用已安装的同版本工具。首次依赖获取需要网络。

在 WSL 的 Linux 家目录（不是 `/mnt/c`）操作，避免大量文件读写拖慢编译：

```bash
sudo apt update
sudo apt install -y git cmake g++ pkg-config libssl-dev libcurl4-openssl-dev
git clone https://github.com/QiGai77/RiOSWatch.git
cd RiOSWatch/software
git rev-parse HEAD
export RIO_BUILD_DIR="$PWD/build-host"
bash scripts/build_host.sh
"$RIO_BUILD_DIR/rios_watch" --waveshare --output "$RIO_BUILD_DIR/offline.png"
```

查看 `build-host/offline.png`：这是实际 C++/LVGL 主机渲染，不是产品概念图。无需模型账号、无需板子。构建脚本也会运行 CTest；如需完整依赖和端到端测试，见 [软件 README](../README.md) 的构建与验证。这里的 `--waveshare` 使用 412 × 412 板型策略；主机不能验证实体触摸、DMA、麦克风或续航。

版本选择：
- 默认 `main` 是仓库当前基线（微雪 22 个应用）。保持 Git 工作区干净，不使用旧自研 PCB 分支或固件。
- [PR #4](https://github.com/QiGai77/RiOSWatch/pull/4) 是 Agent 修复，完成 R36；[PR #5](https://github.com/QiGai77/RiOSWatch/pull/5) 是微雪外设、原生 UI 修复，完成 R60。二者仍为草稿，不会因本指南自动合并。PR #5 的 RTC、TF 本地音乐、休眠显示、声音和串口自检增强，在下文均特别注明。
- 想阅读对应实验分支，可在自己的新 clone 使用 `git fetch origin fix/waveshare-146-peripherals`，再 `git switch --detach FETCH_HEAD`。不同分支不能混用固件、资产和配置。正式集成版本需在同一个提交重新编译并验收。

## 3. 编译、备份和烧录

### 3.1 编译当前目标（不会碰 USB）

在 `software/` 中，检查 Arduino CLI 与芯片包：

```bash
arduino-cli version
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.11 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
export RIO_LVGL_DIR="$(bash scripts/bootstrap_lvgl.sh)"
bash device/rtos/build-rtos.sh . build-waveshare
find build-waveshare -name target-build-evidence.json -print
```

LVGL 固定为 v9.4.0 的指定提交。工具会使用 16 MiB Flash、OPI PSRAM、QIO、custom partition、USB CDC 对实际 `waveshare_146.ino` 编译。在独立生成的 run 目录中查看 `compile.log`、`out/waveshare_146.ino.bin`、ELF、`target-build-evidence.json`；该 JSON 记录输入、工具链、镜像 SHA-256 和 UI 包哈希。**不要直接烧录 .ino.bin**，它不是完整可发布镜像。Windows 原生构建的高级入口见 [RTOS 手册](../device/rtos/README.md)（PowerShell 脚本同样仅编译）。

### 3.2 开箱先检查官方系统，再备份

1. 通电保留出厂演示，检查显示、触摸四边、BOOT/PWR、扬声器、USB 是否正常。不要先擦除 Flash。
2. Windows 设备管理器 → 端口，记下本板的 COM 号。数据线应可传输，关闭占用串口的监视器。按住 BOOT，拔插 USB，连接后松手进入下载模式（按 [微雪 FAQ](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46/FAQ)）；下载模式可能对应另一个 COM 号。
3. 以下为 Windows PowerShell **只读备份命令**。先安装官方 [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/) v5 版本；把 COM7 换为设备管理器实际端口，备份保存到仓库以外的私人目录，不覆盖已有备份。

```powershell
py -3 -m venv "$HOME\rios-flash-tools"
& "$HOME\rios-flash-tools\Scripts\python.exe" -m pip install "esptool>=5,<6"
$Esp = "$HOME\rios-flash-tools\Scripts\python.exe"
$Port = "COM7"
$Backup = "$HOME\rios-board-factory-16mb.bin"
if (Test-Path $Backup) { throw "Backup exists; choose a new filename" }
& $Esp -m esptool --chip esp32s3 --port $Port flash-id
# 确认芯片和 16 MB Flash 后再执行下一行：
& $Esp -m esptool --chip esp32s3 --port $Port --baud 460800 read-flash 0x0 0x1000000 $Backup
(Get-Item $Backup).Length
Get-FileHash -Algorithm SHA256 $Backup
```

完整备份应为 16,777,216 字节。若设备不支持读出/芯片不匹配/读失败，请停止，不擦除、不强制绕过芯片保护。读出内容可能包含设备数据、凭据，勿上传。保留 SHA-256 与板号，并确保已下载正确的 [微雪官方恢复固件](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.46/Firmware-Flashing)。

### 3.3 RiOS 首次刷机的发布门槛（目前尚未完成）

RiOS 当前使用以下分区；它们不是通用烧录地址，须与所选提交的 [分区表](../device/rtos/waveshare_146/partitions.csv)、实际编译记录完全一致。

| 分区 | 偏移 / 容量 | 用处 |
| --- | --- | --- |
| `app0` | 0x10000 / 4 MiB | 首个应用槽 |
| `app1` | 0x410000 / 4 MiB | 第二应用槽；有分区不代表 OTA 已交付 |
| `rio_assets` | 0x820000 / 0x7c0000 | 原生 SVG/UI 资源包，SHA-256 校验 |
| `rio_cfg` | 0xfe0000 / 0x10000 | 自己生成的 NVS 私人配置 |

首次带板联调由维护者在已备份的专用板上进行。正式提供给新手的 release 必须包含已审核的完整 bootloader/partition table/应用/必要启动数据、UI 资源包、各文件哈希、匹配板型与准确偏移的烧录清单，以及出厂恢复路线，且通过实体板点亮和自检。以后按 release 的清单，在 Windows 官方 Flash Download Tool 或 esptool 选择 ESP32-S3、真实 COM 口、写入已核验的镜像后重新上电。**目前没有经过带板验证的这一套 RiOS release 清单；不要自行拼接上述地址、将 CI 编译产物当正式镜像写入、擦除全部 Flash，或使用旧板 OTA。** 先完成 3.1、3.2 和第 4 节。正式可刷版会另行发布并更新本节。

## 4. 让 RiOS 接入真实 Agent

系统是三部分，不是手表独立跑大模型：

```mermaid
flowchart LR
    W["手表端 · ESP32-S3<br/>触控 / PTT / LVGL"] <-->|"2.4G Wi-Fi + 私有 HTTPS"| G["你的电脑或网关<br/>任务 / 审批 / 文件"]
    G <--> P["Pi Durable / Native Agent"]
    P <--> M["DeepSeek / 可选 Codex"]
    G <--> V["本地 Whisper / Piper"]
    G <--> C["授权电脑 / Android / 连接器"]
```

### 4.1 先在电脑启动（无板也可测试）

在 `software/` 下的 Bash：

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements-v3.txt
npm --prefix gateway/pi_agent ci --ignore-scripts
export RIO_GATEWAY_TOKEN="$(python -c 'import secrets; print(secrets.token_urlsafe(32))')"
python rios.py --workspace "$HOME/RiOS-data" --documents --agent-engine native
```

第一次用 Native 离线模式做本地任务，不需要 API key；默认只监听 localhost。工作区只放自己明确授权的测试文件。正式使用 Pi 时，保持同一个安全 token（私人环境变量），将模型密钥通过本地密码管理器/交互输入设置，再改为：

```bash
read -rsp "DeepSeek API key: " DEEPSEEK_API_KEY; echo
export DEEPSEEK_API_KEY
python rios.py --workspace "$HOME/RiOS-data" --documents --agent-engine pi --pi-provider deepseek
```

模型账号与可用模型因供应方而异；也可按 [Pi 登录手册](../gateway/pi_agent/GATEWAY.md) 连接自己明确授权的 Codex 账户及支持的模型 ID。不能保证账号额度或免费调用。未配置模型的真实对话显示不可用，不自动借用其它账号。密钥不写源码、Git 或固件。

### 4.2 私有 Wi-Fi 与 HTTPS（实体板接入的准备步骤）

网关及板子连同一可信 2.4 GHz 网络。电脑查实际私有 IPv4（Windows `ipconfig`、WSL/Linux `ip addr`）。如果 WSL 使用 NAT，宿主机 IP 未必能直接访问 WSL；建议先用 Windows 原生网关或受控、可达的 Linux 主机，确认客户端真实可达。给所选 IP/DNS 配置带正确 SAN 的 TLS 证书，CA 由自己信任，私钥留在网关主机。参照 [私有 LAN TLS](../gateway/README.md#private-lan-tls-explicit-opt-in)，仅开放自己的私有网络，不公开 8765/8767，不关闭验证。

例如在 Linux/Bash 启动（替换真实 IP 和证书路径，保持前面的 token、模型环境）：

```bash
python rios.py --workspace "$HOME/RiOS-data" --documents --agent-engine pi --pi-provider deepseek \
  --tls-bind 192.168.1.20 --port 8765 \
  --tls-cert "$HOME/RiOS-tls/gateway-cert.pem" --tls-key "$HOME/RiOS-tls/gateway-key.pem"
```

从主机检查认证快照（使用真实 CA；不要截图/复制 token）：

```bash
curl --cacert "$HOME/RiOS-tls/ca.pem" -H "Authorization: Bearer $RIO_GATEWAY_TOKEN" https://192.168.1.20:8765/v1/snapshot
```

状态应返回有效 session、任务等真实 JSON；TLS 错误先修 CA、SAN、系统时钟、IP 和路由。网关证书必须能由腕端配置的 CA 验证。将手表连网需要私有 NVS，当前不是扫描二维码或在表上直接输入 Wi-Fi 的量产配网流程。

### 4.3 生成手表的私人配置（先生成，不刷写）

下载可信 [Espressif NVS Partition Generator](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_partition_gen.html) 并按照其对应版本安装依赖。使用实际已准备的 `nvs_partition_gen.py` 脚本和上述网关 CA：

```bash
mkdir -p "$HOME/RiOS-private"
python device/rtos/scripts/provision_waveshare.py \
  --generator /absolute/path/nvs_partition_gen.py \
  --ca "$HOME/RiOS-tls/ca.pem" \
  --output "$HOME/RiOS-private/rio_cfg.bin"
```

程序会交互询问 SSID、Wi-Fi 密码、网关 HTTPS origin（如 `https://192.168.1.20:8765`，不能带路径）、同一网关 bearer token。密码与 token 隐藏输入。输出为 64 KiB 私人 NVS 镜像，**默认未加密**，不提交、不分享、不要写进截图；如已存在脚本拒绝覆盖。到实际已审核的烧录清单阶段才写 `rio_cfg`，恢复/改 Wi-Fi 也需用匹配的配置重新安全 provision。无合法配置时 UI 可离线运行，网关不连接。

### 4.4 可选能力

- **语音**：按 [本地语音指南](../gateway/LOCAL_VOICE.md) 先安装 faster-whisper（中文推荐 small）与 Piper，准备本地模型，设置 ASR/TTS provider 和路径后重启网关。默认语音 disabled；可分别授权 DeepSeek 语音 API；本地配置失败不会偷偷降级收费。
- **电脑工作区 / 终端 / GUI**：按 [Connect V2](CONNECT-V2.md) 在普通用户身份下启动独立 Companion（只指定某项目目录），用一次性配对码、腕端审核和本机独立审核。真实 Windows、Android 硬件控制尚待验收。不要开放任意 shell 到公网。
- **手机通知、通话与远端媒体**：网关在私有 TLS 下加入 `--phone`，按 [Android 伴侣目录](../companion/android/) 用一次性配对信息，选择通知范围和权限；媒体/通话取决于实际来源及系统授权。不是蓝牙电话手表，未提供独立蜂窝通话。
- **GitHub/Gmail/Calendar/Drive**：按 [连接器授权](../gateway/connectors/README.md) 接入自己的最小权限 token/OAuth，开启只读连接器。工具提案先审后读，结果不会自动回传给模型。
- **Skills、MCP、提醒、记忆**：对应网关服务按 [Agent 架构](0.1.0/AGENT-ARCHITECTURE.md)、[个人服务](personal/README.md) 配置；数据存于私人工作区。MCP 并非任意系统权限，Skills 不是后台自动执行命令。

## 5. 首次使用和操作

在未来已验证的实体固件上，接电进入 RIO 首页；按界面引导或 Settings 设置语言、个人偏好和语音，网络仍使用已 provision 的配置。未连网会有 Gateway offline 等真实状态。

| 操作 | 行为 |
| --- | --- |
| BOOT 短按 | 返回首页 |
| BOOT 长按 / 屏幕麦克风按住 | 录音，松手提交；语音服务开启才可识别与播报 |
| 首页点 RIO / 对话入口 | 文本对话；播报时可停止 |
| 首页长按 RIO，或灵动岛应用入口 | 打开应用列表；左右切组 |
| Tasks / 灵动岛任务 | 展开任务、审批、附件、进度；可停止具体任务 |
| 审批页 | 看清操作、目标与范围，再批准或拒绝；涉及电脑还需本人本机确认 |
| 返回、设置 | 返回上一页；调整语言、个人资料、外观、音量/静音、灵动岛显示等 |
| PR #5 PWR、有效触摸/摇动 | 唤醒屏幕（不把唤醒触摸当作审批点击）；不是长按关机承诺 |

**第一个真实任务**：先在授权工作区的 inbox 存入自己写的 `hello.txt`，例如内容 `hello RiOS`；连接模型后对 RIO 说「计算 hello.txt 的 SHA-256」，核对精确提案，批准。任务列表应显示实际状态，完成后打开校验报告附件；没有配置模型时先按 [Gateway 本地任务](../gateway/README.md) 走明确的非模型本地任务接口，不要把示例卡片当作成功。随后试「查看任务」「停止任务」「现在几点」「未读通知」，其中受支持的确定性短语可走网关 fast-path，不必调用模型。取消已派发操作不一定能撤回物理动作或抵达供应商的请求。

## 6. 所有腕端功能

以下为微雪 profile 的实际 22 项固定 launcher 路由（不是参考旧板的 28 项）。PR #5 在有有效 TF 音乐时增加第 23 项。联网项需要对应服务和授权，尚无实体板/真实个人账户全测。

| 分组 / 应用 | 怎么用、依赖与限制 |
| --- | --- |
| Agent · Settings 设置 | 管理 RIO 个性设置、模型配置、语言、主题、语音及网关状态；凭据留在电脑，不在表上填模型 key |
| Agent · Connectors 连接器 | 查看已配置来源，提交精确只读请求，按审批后取附件 |
| Agent · Skills | 查看选定的技能/指导；主机需配置，不自动授权执行 |
| Agent · Automations 自动化 | 查看和管理已接入的计划、提醒、hooks，受网关权限约束 |
| Agent · Files 文件 | 通过授权文件根/任务附件浏览 PDF、Word、PPT、Excel、文本、代码、图片；主机设置文档转换依赖，腕端分页/预览 |
| Agent · Notifications 通知 | 查看任务完成、提醒、已授权手机通知；打开查看/标已读，回复草稿不自动发送 |
| Everyday · Clock 时钟 | 显示同步时间；无可信时间显示不可用；PR #5 在有效 RTC 条件下支持离线恢复 |
| Everyday · Calendar 日历 | 看本地月历，联网时看已授权日程；日历服务未配时无远端日程 |
| Everyday · Alarm 闹钟 | 设置时分、启用、停止/稍后；PR #5 离线提示音需实际扬声器可用 |
| Everyday · Timer 倒计时 | 选时长、开始、暂停、重置；到点提醒；PR #5 同一受控音频路径 |
| Everyday · Stopwatch 秒表 | 开始、暂停、重置，PR #5 修复极长计时上限 |
| Everyday · World clock 世界时钟 | 查看时区城市时间；需要可信系统时钟 |
| Connected · Phone 电话 | 已配对来源提供通话状态及允许的接听/挂断入口；未验证实际手机 |
| Connected · Music 音乐 | 控制已授权且活跃的远端媒体源：播放/暂停、上一曲/下一曲；无来源时禁用 |
| Connected · Camera 相机 | 仅已授权外部设备相机相关入口；板上没有相机，真实操作待验证 |
| Connected · Weather 天气 | 查看/刷新所接入的天气数据；没有来源就明确不可用，不伪造定位 |
| Tools · Level 水平仪 | 平放或轻转板子，读取有效六轴加速度倾角；真机校准待测，PR #5 运动时抑制错误倾角 |
| Tools · Calculator 计算器 | 本地基础四则运算、清除 |
| Tools · Flashlight 手电筒 | 显示屏白光照明，不是独立 LED 手电筒 |
| Tools · Controls 控制中心 | 音量、静音、亮度/勿扰等设备控制，按实际可用项显示 |
| Tools · Battery 电池 | 显示 ADC 采样电压（有有效读数才显示），不是精确电量百分比/剩余续航 |
| Tools · About 关于 | 查看系统版本及板型信息 |
| Everyday · Local music（PR #5 条件入口） | TF 卡 `/rios/music` 中放 24 kHz 单声道 16-bit PCM WAV，卡在开机时只读挂载；最多扫描 128 个条目并收录 32 首，重新插卡需重启。音频通道和曲目有效才出现入口；语音优先，播放/暂停/切曲/停止；不格式化卡 |

首页的 RIO 智能体、任务与灵动岛不计入 22 项：支持文本/语音交流、任务进度、审批/拒绝、暂停/继续/停止（按服务状态）、附件校验与预览、多个并行任务、记忆管理和提醒等。模型、工作流、终端动作、文件生成、手机、音乐及实际账号操作依赖实际连接；不等于所有功能可以完全离线。心率、GPS、健康历史、训练、噪声计、未 provision 的小程序等不会作为本板当前功能露出或承诺；当前不支持量产 OTA、自动公网中继、独立手机通话、相机识别及准确续航估算。

## 7. 排查和恢复

| 现象 | 怎么查 |
| --- | --- |
| USB 不识别 / COM 消失 | 数据线、设备管理器、关闭监视器；按住 BOOT 重新接 USB，使用实际下载模式端口 |
| 编译失败 | 核对 Arduino CLI 1.6.1、core 3.3.11、固定 LVGL、Python、16M/OPI/QIO；查看 compile.log，勿替换板型 |
| 黑屏、触控偏移 | 先停机、确认正确板号和分区/资源完整性；未来在专用板排查 DMA/触摸。不要循环擦写；恢复出厂请遵循官方说明 |
| Gateway offline | 2.4 GHz 网络、私有地址、端口、防火墙、CA/SAN、时钟、token；不要禁用 TLS |
| Agent 不回答 | 检查 provider、模型、密钥、Pi 依赖、额度及网关日志；模型禁用与断网不能冒充成功 |
| 语音不工作 | ASR/TTS 独立开启、模型路径与音频 BSP；先在电脑按本地语音测试，再带板讲话/播报 |
| 文件/连接器/手机按钮不可用 | 启用对应服务、同一正确会话、精确授权；读取状态，不跳过审批 |
| 电池电压不显示 | 不接未知电池；检查官方接口和采样，实测用万用表、未校准前不当作电量 |
| TF 卡不出现（PR #5） | 启动前插入兼容 FAT 媒体和合法 WAV，重启；不格式化现有数据 |

### PR #5 带板自检（刷机后才执行）

在所选 PR #5 或后续集成版、`software/` 下，安装 pyserial，指定实际 USB CDC COM 端口：

```powershell
py -3 -m pip install pyserial
py -3 device/rtos/scripts/waveshare_selftest.py --port COM7 --output test-report.json
```

也可用 115200 baud 串口监视器发送 `rios-selftest` 换行，读取 `RIO_SELFTEST` JSON。脚本只收集观察，不烧录、改配置、联网或透露凭据。仅 worker ready 不是声音/账号验证。带板验收逐项记录：屏幕与触控四边、BOOT/PWR、亮灭屏、安全取消、RTC 时间保持、TF 读卡、声音与语音、ADC 与万用表、断网重连、真实授权 Agent 任务、待机功耗及长时间稳定性。记录实际结果而不是预先打勾。

## 资料与当前证据

- [软件 README](../README.md) · [微雪板级指南](../device/boards/waveshare_146/README.md) · [RTOS](../device/rtos/README.md) · [网关](../gateway/README.md)
- [PR #4 最终 CI](https://github.com/QiGai77/RiOSWatch/actions/runs/52619141182)：host / target-changes 通过，Python-only 固件步骤预期跳过。
- [PR #5 最终 CI](https://github.com/QiGai77/RiOSWatch/actions/runs/52615754619)：host / target-changes / ESP32-S3 compile-only 通过；最新 native CTest 48/48、80 个实际 LVGL 界面检查通过。
- 真实 Waveshare、个人模型账户、手机桥接、功耗仍待验收。两草稿 PR 与主分支之间要先完成集成，不要把不同提交的二进制混合刷机。
