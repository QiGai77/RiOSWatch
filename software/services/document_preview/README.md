# RiOS 文件资源管理器 / 文档预览模块

独立软件模块，未修改 RiOS 主仓、Bridge 或在线模拟器，不发布 GitHub。真文件真实转换，非模拟格式截图。**主机与 HTTP 已验收；尚未接入 LVGL 页面/ESP32 目标编译或物理手表。**

## 功能与支持格式

- 授权根目录资源列表：文件夹、父目录、分页（1–12 项，默认8）、文件类型 icon 键、可预览状态。腕端只传不透明节点 ID，永不传绝对路径。支持 UTF-8 文件名，跳过隐藏文件、非普通文件和符号链接；Linux dir_fd+O_NOFOLLOW 逐级打开阻止路径逃逸/替换符号链接。
- PDF：PyMuPDF 真正渲染每页与局部裁剪。保留页布局；加密 PDF 不支持。
- Word .docx 与 PPT .pptx：实际 LibreOffice 独立 profile 转 PDF，再逐页真渲染。拒绝宏、外链关系、嵌入对象、异常 ZIP。旧 .doc/.ppt/.xls 暂不支持。
- Excel .xlsx：真正只读的单元格表格视图，3列×10行分页；公式显示原式而不执行、不伪造重算值。不是原 Excel 印刷布局或图表渲染。此次 LO 表格转换超时，使用此更适合圆表的可靠表格视图。
- 纯文本/代码（UTF-8）、CSV/TSV：实际内容重排分页，中文字体，本地渲染；不是运行代码。
- PNG/JPEG/WebP 静态图片：实际解码、裁剪，拒绝动图和超大像素。
- 160/240/320 方形视窗置于466×466圆屏中央。320方形为内接安全区域，四角不会遮挡；上、下各约73px可显示文件名、页码及控件。1×/2×/3×分块缩放，PDF/Office从原页重新裁剪并渲染；PNG 与 RGB565 little-endian 两种编码，明确大小/哈希/页元数据。RGB565 160/240/320 分别为51,200/115,200/204,800 bytes，应在腕端用 PSRAM 有界缓冲，默认160缩略图，用户明确放大才选320。
- 文件≤16MiB，文本≤256KiB，单预览≤64页，最多8个常驻预览记录（资源和任务分别使用LRU），目录扫描≤512项，opaque ID map≤2048（根节点保留、旧节点需重新进入目录）；转换30秒超时。适合用户本人明示授权文件，不是面向恶意多租户文件的完整进程沙盒。Office独立配置、最小环境变量白名单（不会继承API密钥）、禁止宏/外链，仍不是完整操作系统级网络/文件隔离沙盒；XLSX不执行公式。

## 真实 localhost HTTP demo

依赖：Python3.10+、Pillow、PyMuPDF(fitz)、openpyxl，Word/PPT需本机 LibreOffice。测试夹具另用 python-docx/python-pptx。

    export RIO_PREVIEW_TOKEN="$(python3 -c 'import secrets;print(secrets.token_urlsafe(32))')"
    python3 http_preview.py --root /绝对路径/专用授权目录 --port 8767

默认仅127.0.0.1，不开放公网，所有端点 require Authorization: Bearer token。除 session 发现外，必须另传 X-RIO-Session 当前 epoch。No logs, no cache。不要把整个个人主目录当作授权根。生产 Bridge 应使用现有 TLS 与用户认证，禁止直接公开此 HTTP demo。

| 请求 | 返回 |
|---|---|
| GET /v1/explorer/session | session_epoch、root_id |
| GET /v1/explorer/{opaque_dir_id}?page=0&limit=8 | parent_id、directory_id、page/pages/total、entries[{id,name,kind,icon,size,previewable}] |
| POST /v1/explorer/open JSON {node_id,request_id} | manifest，explicit open 才读取选中文件；相同 request_id 幂等 |
| GET /v1/tasks/{task_id}/attachments/{attachment_id}/document | manifest: session_epoch,task_id,attachment_id,name,kind,icon,sha256,pages,sizes,zoom,formats,view_mode |
| GET 上述 /document?page=0&zoom=2&x=1&y=0&size=320&format=rgb565 | 实际字节，X-Width/Height/SHA256/RIO-Session/Task-ID/Attachment-ID/Page/Pages/Zoom/Tile-X/Tile-Y，Content-Length；format=png 可直接显示 |

演示服务 task_id/attachment_id 是预览会话内部 opaque 数字范围，不是生成假的运行任务。Bridge 正式接入时直接用已验证任务附件的真实 ID 和源文件 fd 调用 PreviewStore.register(epoch,tid,aid,fd,name)，同一个 PreviewStore 服务 manifest/render。禁止外部用户提供任意文件路径。资源管理器入口单独实例化 Explorer(owner_authorized_root,epoch)，切换会话销毁实例，所有路由认证后调用。必须序列化 store/explorer 使用或增设互斥锁；HTTP demo 已序列化。

## MCU 接入建议（未合并）

原生 LVGL Apps 增加“文件”入口。列表每页最多8行，类型 icon 对应已有矢量图标，进入目录/父目录；只有显式打开时提交 node_id，获取 manifest。全屏上下显示文件名、页码，旋钮或滑动翻页，双击或按钮切换1/2/3×，tile x/y 以原始页归一网格。未支持格式显示真实原因，不自动扫描手机或电脑。路径不下发；未通过现有 scoped TLS 认证不得请求。

preview_view_state.h 是独立纯C++请求生命周期辅助：把 epoch、task、attachment、page、zoom、tile、size、local nonce 冻结在请求里，切换页、关闭、掉线后迟到回复不能覆盖当前页面；下载 worker 必须验证 X-SHA256 以及每个响应身份头，UI accept 后才复制 RGB565，释放动态缓冲。现有 RiOS 160×160 setter 不能直接接320数据，实机接入需新增有界PSRAM画布及 scoped API，而不是改写旧 setter 大小常量。

## 验收

    PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v test_preview test_http_preview
    g++ -std=c++17 test_view_state.cpp -o /tmp/rios-doc-view-test
    /tmp/rios-doc-view-test

已实际构造并渲染7种独立真实格式测试文件；PDF2、DOCX2、PPTX2、XLSX2、代码3、文本1、图片1页。每种输出320 PNG和160 RGB565。分页不同内容、跨任务、错epoch、超限尺寸/tile、目录层级与符号链接替换拒绝、真实HTTP认证和幂等均验证。圆表图为真实渲染结果的静态排版示意（不是已烧录手表）：test-output/Watch-preview-contact-sheet.png。未测试真机触控、PSRAM 峰值或 LVGL 帧率。

## V3 immersive 466×466 reading

In native Files, tap the preview itself or the Full control. The host converter sends
a genuine 466×466 RGB565 viewport (434,312 bytes, scoped page identity and SHA-256
validated before display), not a stretched screenshot. The screen is clipped to the
round display, so some page corners may be outside the visible circle: use zoom and
pan. In full mode, a light tap toggles controls; swipe left/right or up/down to change
pages at 1×, or pan tiles at 2×/3×. Turn the crown to zoom. Tap Exit full or use Back
to return to normal viewing. For a task screenshot, open its existing thumbnail and
select Open or tap the image to load the original authorized image via the converter.
The prior 160/240/320 modes are retained.

Two bounded full-size RGB565 buffers may transiently coexist on the ESP32 (network
worker and UI owner; about 0.83 MiB total PSRAM). If memory or converter is unavailable,
show an error rather than pretending to render. Native host document integration and
existing gateway screenshot regression passed; real ESP32 V3 display/memory performance
and target compilation still need verification.

预览缓存淘汰时删除对应临时副本，不删除原文件。任务附件可经原始 SHA 验证后重新渲染；浏览器资源只有明确重新打开才会创建新快照。同名、同格式且 SHA 完全相同的资源复用已有不可变预览。旧请求 ID 的 opaque 所属关系保存在会话临时数据库中，已淘汰的请求返回 409 replay_expired，而不是悄悄读取已变更的文件。重新打开请使用新的请求 ID。

## Wrist-first document summary

In the normal preview at 1x, tap Summary to read the existing gateway's bounded
first-page text extract; scroll it using touch or the crown. The client verifies
the current document identity, digest, format and page count before displaying
it. Back to page preserves the original preview, including full-screen mode.
A long document displays a recommendation to use the computer. This does not
automatically open the file on another device or invoke a language model.
Native HTTP and LVGL integration exercises both PDF resources and task text
attachments. Actual watch display performance remains unmeasured.
