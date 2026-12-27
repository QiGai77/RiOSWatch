# RiOS Connect · PC / Android 工作区桥接 v1

**真实本机进程，不是模拟任务。** 这是独立的 RiOS Companion 扩展，同时提供移动端控制页和可供 LVGL 网关接入的 HTTP JSON API。在线模拟器的「设备工作区」入口仅打开本地 Companion；本仓库现包含原生 gateway 接入增量。

## 腕端终端任务状态

新版 Bridge 提供身份与 digest 校验不变的轻量 job status 接口。Gateway 运行期间只轮询捕获字节数、距最后一次输出的时间及任务状态，腕端卡片显示该元数据，不反复传输 stdout/stderr，也不把未经审阅的原始日志注入模型。旧 Bridge 自动沿用原状态接口。任务终态支持实际退出码，已执行而取消的任务仍可交付捕获的部分日志；完整输出以经 SHA-256 校验的 `terminal-result.json` 附件读取。输出仍有原本的大小上限，不提供无限流式终端或任意 shell。

## 功能

| 功能 | 当前实现 |
|---|---|
| 工作区 | 本机启动者选定项目目录；列目录、读取 UTF-8 文件、创建文件、带原 SHA-256 的覆盖编辑 |
| 终端 | 原生 argv、PowerShell/CMD 或 Linux/macOS Shell；在相对工作目录运行、有界输出、真实退出码、超时、停止单一进程 |
| Windows | 选用普通用户身份、显式启用桌面；审批后截图、按最新截图定位单次点击；真实设备尚未验收 |
| Android | 显式指定已授权的 ADB serial；状态、截图、点击、滑动。无需 root；实际 OPPO 尚未验收 |
| 安全 | 一次性配对码、15 分钟会话、逐次 PC 操作审批；可在本机授予最多 15 分钟开发会话，然后在 paired 客户端确认精确工作区命令 |
| 移动网页 | 同源，自适应手机显示；终端输出、编辑器、截图与任务记录 |
| 实体 LVGL 手表 | 提供网络协议；本版本尚未将新接口编译进 ESP32 固件。不能把网页联调当真机验收 |

## 1. Windows 开始

必须使用自己的电脑、非管理员身份、自己选定的项目目录。**先准备 Python 3.10+**。

解压包，双击 `Start-RiOS.cmd`。选择自己的项目目录（如 `D:\RiOSWorkspace`，需要已存在）。默认只监听 127.0.0.1，不开防火墙，不注册服务，不后台运行。

或者在 PowerShell 运行：

```powershell
py -3 bridge.py --workspace "D:\RiOSWorkspace"
```

在电脑浏览器打开控制台显示的 URL，默认 http://127.0.0.1:8767/。
在程序控制台输入 `pair`，将一次性码输入网页，配对成功。不会把码写入磁盘或模型。

## 2. 电脑作为开发工作区

例如，网页选择「终端」→ 直接执行 argv，提交：

```json
["git","status","--short"]
```

也支持明确选择 PowerShell/CMD 或 Shell，再输入命令。系统以数组执行，默认无隐式 shell。每个命令先生成唯一 ID 与完整 digest；电脑程序控制台输入：

```text
pending
approve <ID> <DIGEST>
```

网页检查已批准状态后只执行一次。终端返回真实 stdout/stderr、exit code、elapsed time。可以停止自己的单项任务。不要执行不理解的命令，不要在管理员终端运行。

**在外面使用时（可选）**：在电脑上通过 `sessions` 获取已配对会话 ID，执行 `dev <SESSION_ID> 15`，再本机输入 `ENABLE-DEVELOPMENT`。仅该配对会话在最多 15 分钟内可在网页确认工作区读写与终端命令；Windows/Android 截图和输入仍须本机单独批准。授权自然到期，或 `lock <SESSION_ID>` 关闭开发授权；`revoke <SESSION_ID>` 撤销连接。不可从网页给自己授予开发权限。

**重要**：工作目录不是 OS 安全沙箱。终端进程可以访问当前普通用户能够访问的资源，项目脚本也可能执行更多代码。仅对你完全信任的配对客户端启用开发授权，运行敏感项目时使用独立 OS 用户/隔离容器。默认不向子进程继承 DS API 密钥等任意环境变量。

文件 API 拒绝绝对路径、隐藏路径、路径穿越、符号链接/Windows reparse point；读写上限 96 KiB。现有文件必须先读取并依据原 SHA-256 提交覆盖。工作区应由当前用户独占，不是针对恶意同机进程的完整隔离。建议先在空项目中试。

## 3. Windows 桌面

如果需要截图及点击，先在你自己的 Python 环境安装 Pillow（可选依赖）：

```powershell
py -3 -m pip install Pillow
py -3 bridge.py --workspace "D:\RiOSWorkspace" --desktop
```

在连接页选择 Windows，提交截图请求并在电脑控制台审批。截图回传后点击准确位置，生成新审批请求。执行前比对最新截图尺寸、图像哈希和前台窗口/PID；发生变化即拒绝，重新截图。仅主屏单击，不自动读取剪贴板、账号、密码或摄像头。图像不在服务器磁盘持久化。窗口变化存在非原子输入竞态，避免在敏感应用、权限提示和交易界面使用。实际物理设备尚需用户逐步验收。

## 4. Android / OPPO

参考 [ADB 官方文档](https://developer.android.com/tools/adb) 与 [scrcpy 官方仓库](https://github.com/Genymobile/scrcpy)。
自己下载官方 Android Platform Tools，打开手机开发者选项/USB 调试，用 USB 连接电脑，在手机上明确接受本电脑 RSA 授权。检查：

```powershell
& "D:\platform-tools\adb.exe" devices
```

用自己的真实设备 serial 启动：

```powershell
py -3 bridge.py --workspace "D:\RiOSWorkspace" --desktop --adb "D:\platform-tools\adb.exe" --serial YOUR_SERIAL
```

连接页选择 Android，状态 → 截图 → 点击/滑动。每次都要看到并批准明确的操作对象。截图变化、旋转、断开或过期就拒绝执行，模型不能任意调用 Android shell。当前使用固定 ADB screenshot/input argv；不是 scrcpy 实时视频流，后续可接入授权的实时画面。

## 5. 手机或手表作为控制端

仅初次本机验收用 HTTP loopback。要在同一私有 Wi-Fi 中访问，请由所有者为电脑的私有 IP 配置**受客户端信任、有正确 IP SAN 的 TLS 证书**，再显式启用私有网监听：

```powershell
py -3 bridge.py --workspace "D:\RiOSWorkspace" --bind 192.168.1.20 --port 8767 --cert "D:\RiOSTLS\cert.pem" --key "D:\RiOSTLS\key.pem"
```

在手机浏览器打开 `https://192.168.1.20:8767/`，完成配对。这里的地址/证书路径仅示例，应改为你的电脑实际 IP 与受保护的证书。不要放行公网、不要跳过证书验证、不要暴露原始控制接口到公共隧道。没有 TLS 时拒绝局域网监听。防火墙只开放到你拥有的可信私有网络。远程跨公网的持久连接尚未实现；未来用已有的安全私有隧道/SSH，而不是把命令端口公开。

ESP32-S3 可按 `PROTOCOL.md` 在已信任 CA 的 Wi-Fi/TLS 客户端接入；凭据仅保留在本次会话内，不写死到源码。实际 firmware 接线与编译尚未完成。

## 6. 测试

```bash
python -m unittest -v test_bridge
```

包括真实本地 TCP/HTTP、真实子进程与写入、禁止跨会话、审批、重放、撤销、文件变化、超时取消、开发会话、固定 ADB 参数 fixture。Windows GUI 与 OPPO 手机上的实际输入尚未执行。

## 开源参考（仅借鉴技术方案，独立实现）

- [VS Code Remote-SSH](https://code.visualstudio.com/docs/remote/ssh)：工作区与工具链运行在远端、前端呈现本机输出的交互。
- [OpenSSH](https://github.com/openssh/openssh-portable)：认证后远程命令与文件传输思路；本版本不自行实现 SSH、也不启用公网 sshd。
- [scrcpy](https://github.com/Genymobile/scrcpy)：Android USB/TCP 授权链接与屏幕/输入分离。
- [RustDesk](https://github.com/rustdesk/rustdesk)：设备连接、显示与输入分离、未来私有 relay。未复制其代码或实现公网 relay。

## Native gateway integration

A real native gateway connection is now provided in [Connect V2](../../docs/CONNECT-V2.md).
Use the root-repository launcher `python -m gateway.connect_v2` with your owner-selected endpoint and
short-lived pairing code. The watch's existing proposal and task contracts are reused.
Explicit workspace exports use `workspace.export` (supported document/code/image suffixes, maximum
8 MiB, distinct owner-local approval); the local companion task detail has a SHA-256 verified download.
No physical Windows/Android/watch device has been verified.

Optional camera control requires explicitly choosing the actual installed app with `--camera-package`
in addition to the authorized USB serial. Open it yourself, request a separate approved camera
screenshot, inspect the real shutter coordinates, and authorize the selected tap. Foreground
activity and a stable 40×40 shutter-control patch are verified; no arbitrary app launching,
camera stream, or claim that a photo was saved. See the V2 document for the native request syntax.
