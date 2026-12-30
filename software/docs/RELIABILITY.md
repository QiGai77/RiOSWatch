# RiOS Watch 0.3.0 software acceptance

从 software 目录执行。Windows 使用 Python 3.12，CI 使用 Ubuntu 和固定版本的 Node。

~~~sh
python rios.py doctor
python rios.py demo
npm --prefix gateway/pi_agent ci --ignore-scripts --no-audit --no-fund
python rios.py benchmark > tasks50.json
~~~

Demo 在临时目录启动本机 HTTP Gateway，使用随机凭据和固定的本地示例文件。仅自动审批该示例，下载核对后关闭服务并清理临时目录。文件系统需要支持硬链接。

## Verification scope

- The [50 named scenarios](../benchmarks/tasks50.txt) reuse 48 existing tests and two additional fault cases. They exercise local Pi, HTTP, tools, cancellation, authorization, artifact validation, memory, reminder and reconnect behavior. Model and remote service responses use fixtures. This measures software regression, not live model success. A missing or skipped scenario fails the command. Individual timings include setup and teardown.
- A reservation belongs to one gateway epoch. Replays after a transient ledger lock must resolve to the same receipt. A retry proposal binds the completed prefix and plan. An old pending approval is never automatically resumed across epochs.
- Run bash scripts/verify-ci.sh for the full native suite on Linux with the prerequisites in HOST_BUILD.md. The 412 × 412 host panel covers 22 app routes and checks virtual voltage, accelerometer validity, expiry and recovery. See build-host/waveshare-all for PNGs and frames.json. Hashes identify renders from one run. Pixel-perfect visual equivalence and physical usability require separate review.
- The [target guide](../device/boards/waveshare_146/README.md) explains compile-only limits and optional real-board telemetry. No physical result is inferred.

## Across Gateway exits

Worker admission now commits a bounded task identity/outcome receipt before the thread starts. A previous run that lost its process lease without a terminal receipt is reported as **unconfirmed**, not completed or cancelled. Known terminal outcomes survive restarts; recovered notices use the existing idempotent, owner-configured notice feed. A live peer using the same workspace is not reclassified. Recovery never dispatches an old worker, revives an approval, or reuses an old service epoch.

With the current bearer token and `X-RIO-Session`, read `GET /v1/tasks/history` for up to 64 recent metadata records from a 512-entry journal. `run_id` and `task_id` together identify a record; numeric IDs alone are only meaningful in their live run. `current_run` distinguishes current versus historical records, and `started`/`updated` are Unix milliseconds. No prompt, tool arguments, credentials or old approval digest are stored in this journal. Terminal records may be evicted only after their notice is settled; a full journal with no safe eviction fails worker admission closed. This is a read-only recovery history, not automatic checkpoint resume or cross-epoch artifact access.

## Review a candidate

Run python scripts/release_evidence.py tasks50.json build-host/waveshare-all/frames.json OUTPUT.zip from a clean checkout of the tested revision. The command checks that both reports belong to the exact clean tracked revision, requires finite timings, and re-hashes the actual host executable and all 27 rendered PNG pixel buffers before packaging the reports, panel provenance, revision and checksums. Stale reports and mutated captures fail closed. Keep firmware build evidence from the matching target job alongside it. No tag, publishing, flashing or owner configuration is involved.

## Firmware integration gate

The 0.3.0 branch preserves the exact 4 MiB OTA partitions and original SVG asset partition. The generated build-stage lossless resource arena is bounded to 2 MiB of PSRAM; current 60 resource entries are verified individually by SHA-256. Read-only SVG descriptors stay in flash, with LVGL raw/expanded glyph-path host fixtures, and the 192 KiB static RAM limit (196,608 bytes) is now a compile-only gate. The 160 × 160 RGB565 UI preview uses at most one lazy, 51,200-byte PSRAM allocation, wiped on revocation and reused at a stable address; allocation failure shows the existing retryable preview-unavailable state. No internal-heap fallback is used. The transport retains independent ownership of its incoming bitmap. Both linked program and actual OTA image must fit within 70% of the slot. The CI evidence reports actual byte counts; physical boot time, memory peaks and power are explicitly pending.
