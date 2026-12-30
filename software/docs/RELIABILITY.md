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

## Review a candidate

Run python scripts/release_evidence.py tasks50.json build-host/waveshare-all/frames.json OUTPUT.zip from a clean checkout of the tested revision. The command packages only the two reports, product version, revision and checksums. Keep firmware build evidence from the matching target job alongside it. No tag, publishing, flashing or owner configuration is involved.
