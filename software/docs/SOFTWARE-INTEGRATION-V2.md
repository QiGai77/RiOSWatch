# RiOS Watch · integrated software V2

The existing original Seed/M3E LVGL interface is retained. The following software
layers are now combined in one checkout. This release is **not a finished wearable**
and includes no guessed PCB pin assignments, production provisioning keys, or physical
watch qualification.

## Run the actual owner-local gateway

Python 3.10+; choose a dedicated workspace, configure a strong `RIO_GATEWAY_TOKEN`
locally, and optionally your own `DEEPSEEK_API_KEY` and `BRAVE_SEARCH_API_KEY`.
Do not save these values in Git or send them to a web page. To enable rendering
authorized task attachments:

```sh
python -m gateway.agent_v2 --workspace /path/to/owner-workspace --documents
```

To browse a separate expressly approved directory, add
`--document-root /path/to/approved-root`. Install the document converter's optional
dependencies as described in [the preview module](../services/document_preview/README.md).
To pair the explicitly running owner-local RiOS Connect companion, add
`--connect-url http://127.0.0.1:8767/` (loopback only) or its owner-configured
private-network HTTPS endpoint and `--connect-ca`. Pair code entry is local and
one-use. Don't expose the control port publicly. Physical inputs, terminal and
file operations require both the exact task approval and owner-controlled approval
on the companion. See [Connect V2](CONNECT-V2.md).

The original `/v1/snapshot`, voice and task routes are maintained.
The additional authenticated V2 Agent endpoints accept bounded exact workflows,
with explicit review before side effects. An ordinary short wrist request such as
`生成 report.docx：电气竞赛计划` uses the old native exact approval page and produces
an actual document after approval when DeepSeek is configured. Longer/multistep
workflows, persistent notes and real searchable public queries use the local CLI;
they are not represented as universally autonomous wrist control. The task results
are read by the native LVGL task center, with page-based actual document preview.
See [Agent V2](../gateway/agent_v2/README.md).

## Software capabilities

| Area | Implementation and boundary |
|---|---|
| AI conversation & files | Actual DeepSeek protocol, press-to-talk, transcription, bounded text and segmented speech, explicit short native draft flow; full complex workflow review via local client. Provider fixture tests, user's real mic/model key not physically retested. |
| Memory / search | Owner-selected persistent SQLite notes, explicit inclusion, configurable official search API; no hidden memory or paid calls in tests. |
| Workspaces & device tasks | Real process, file list/read/write/export, actual result metadata, individually approved screenshot/input and Android foreground camera shutter; physical personal PC/phone not tested; no persistent public control. |
| Files | Real native folder list, authorized PDF/Office/text/image conversion, page/zoom and actual task attachment; legacy formats, encrypted files and pixel-perfect spreadsheet graphs unsupported. |
| Daily applications | Real LVGL clock/calendar/timers/stopwatch/calculator/white-screen light/quick controls, local notification & DND, explicit weather and authorized calendar data, alarm persistence. No fabricated heart rate/SpO2; board-side measurement and alerts require hardware. |
| Web | Owner-local read-only view of real approved gateway/companion jobs, fixed Open-Meteo endpoints, optional browser-local notes and local imports, hosted simulator cannot reach private control service. Office browser import is text/tabular extraction, not exact rendering. |
| Embedded | Configure-only board BSP, FreeRTOS task owners and bounded mailboxes, ESP32-S3 target compiler, GPIO/crown, I2S, BLE provisioning, RTC, NVS and display/sensor/alert contracts; compile-only fixture is not a flashable hardware product. |
| Not completed as a physical watch | Real display/touch/power/IMU integration, direct smartphone OS message and phone-call sync, health and GPS tracking, Wi-Fi/BLE RF, OTA product lifecycle, battery life, payments, waterproofing, unrestricted autonomous device actions. Professional CAD/PCB files must use separately authorized real installed tools. |

## Reproduce

Use the same pinned LVGL and nlohmann JSON revisions in the existing
[CMake build instructions](HOST_BUILD.md). Run CTest, Python service/agent/Connect
integration tests and browser Worker tests. For ESP32, run the compile-only RTOS
build with the official Arduino ESP32 3.3.11 environment; see
[RTOS validation](../device/rtos/VALIDATION-v2.md). No flash operation should be
performed until the actual board and screen FPC/BSP are verified.

### Final integration evidence (2026-12-26)
- Native LVGL + host gateway build: 17/17 CTest (including live document folder,
  actual PDF page, zoom and task file integrations).
- Python Agent, combined Gateway, Connect and daily services: 35/35.
- Web Worker: 9/9; simulated task regression; actual loopback read-only
  Gateway + approved Companion job/output and SHA-256 attachment checks passed.
- ESP32-S3 actual target link: 2,736,287 / 3,145,728 B flash (86%),
  158,032 / 327,680 B static RAM (48%). Compile-only, no flash.
- Live weather/network provider and physical device tests remain outstanding.
- The hosted simulator is a preview; the read-only viewer runs locally.
