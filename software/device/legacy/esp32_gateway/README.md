# Optional ESP32-S3 independent Wi-Fi/TLS gateway link

This is a native MCU **transport module**, not a complete hardware BSP or a replacement for the
desktop adapter. It is disabled unless the device application explicitly calls its start function.
No built-in SSID, password, endpoint, CA, bearer token, Wi-Fi provisioning, secret log or persistent
credential storage. Wi-Fi persistent mode is disabled. The owner must explicitly select the
network and trusted gateway; use a dedicated station connection (this module manages Wi-Fi and
disconnects its station on stop). TLS verifies the supplied PEM certificate, never setInsecure.
The board must obtain trusted civil time first (e.g. trusted RTC or explicitly configured time
source); if the clock is not initialized, the link stays offline. Do not bypass cert checks or
trust unknown roots. An RFC1918 TLS gateway is available via the gateway README; the certificate
SAN must match the chosen hostname/IP. Use a secure, owner-controlled provisioning channel and
never commit the config. No external network access is needed to build.

## Application integration

Compile rio_esp_gateway.cpp, rio_esp_gateway.h and rio_wire.h alongside actual RiOS app and 
device-port sources, in Arduino ESP32 core 3.3.11. After initializing rio_app/device on the sole UI
thread, construct RioEspGatewayConfig from securely provisioned owner values:
```cpp
RioEspGatewayConfig config{owner_ssid, owner_password, owner_https_origin,
                           owner_ca_pem, owner_gateway_token};
if (explicit_owner_opt_in) rio_esp_gateway_start(config);
```
The origin must be HTTPS with host/address and optional port, not a URL path or credential-bearing
URL. Config values are bounded (SSID <=32, password <=64, origin <=159, PEM <=4095, token 32..256 bytes).
The supported connection is 466×466 native RiOS model; there is no board-specific panel/touch driver
in this module. Call rio_esp_gateway_poll() from the UI thread during normal polling. Stop explicitly
using rio_esp_gateway_stop() on the same UI thread; UI clears scoped data immediately, and the
worker shuts down once outstanding bounded network operation returns. A stop cannot unsend a POST
already received by the gateway. Do not run another app gateway adapter concurrently.

Network worker uses FreeRTOS task with bounded queues (4 events, 4 results), one bounded 16KiB HTTP
body and bounded JSON tokenizer. Never touches LVGL or UI model. Certificate validation, bounded
connect/handshake/read timeout, no redirect, no proxy or external service discovery. Remote epoch
and snapshot sequence validated, local epoch strictly increases on fresh connections, stale task
requests include generation and exact task/nonce; response acknowledgement must match the task ID.
Queue overflow and invalid/stale snapshot fail closed, clearing old session. Continue and stop are
actual authenticated POST /v1/actions with exact epoch and task ID; no retry of actions after timeout.
Snapshot supports max six task records, truthful progress/title/status/counts and kinds. There is no
arbitrary shell, device control or model call within this client. The MCU also receives one pending gateway proposal with full action/scope, exact id, epoch,
64-hex digest and bounded TTL. Approve/reject sends authenticated POST /v1/proposals/{id}/decision;
accepts ACK only when same id, remote epoch and digest match and state confirms submitted,
awaiting_operator or rejected as appropriate. No decision is sent without UI approval. New epoch
invalidates previous approval; disappearance revokes pending UI proposal. Companion still requires
separate operator approval. Image/file retrieval, service data, voice/chat/agent planning are
**not** yet migrated to MCU link; counts may show from gateway, but contents and attachment metadata are not fetched.
The native host retains those capabilities.

## Validation

Host decoder test (actual parser; no Wi-Fi):
```sh
g++ -std=c++17 -DLV_CONF_INCLUDE_SIMPLE -I. -Iinclude -Ithird_party/lvgl \
    device/legacy/esp32_gateway/wire_test.cpp -o /tmp/rios-mcu-wire-test
/tmp/rios-mcu-wire-test
```

Target compile-only fixture: use the existing RiOS compile staging script/recipe to copy the
same current first-party app, assets, pinned LVGL 9.4.0 library and config to a separate new Arduino
sketch directory named esp32_gateway_compile_only. Copy the three adapter files into staged
src/app; replace the staged sketch with this directory's compile_only.ino renamed
esp32_gateway_compile_only.ino. Exclude wire_test.cpp. Compile with the installed core's
`esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc`
FQBN and a separate output folder. The fixture uses no real credentials, opts out by default and
has a fake display/touch; its volatile opt-in branch links the HTTPS adapter. **Do not flash this
fixture.** No physical Wi-Fi, RF, TLS-on-device, heap/power stress, actual watch I/O or physical
remote operation has been performed. Target build and actual physical verification are distinct.

Target compile-only with task + exact approval transport: PASS, Arduino ESP32-S3 core 3.3.11, app 2,380,391 / 3,145,728 bytes (75%), static RAM 151,220 / 327,680 bytes (46%); 176,460 bytes left before dynamic allocations. Actual TLS/worker runtime heap peaks remain unmeasured.
