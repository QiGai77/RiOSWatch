# Device port · MCU application integration

This is a native LVGL 9.4 software port, not a board-specific BSP. It includes no pin assignments, panel init commands, PMIC initialization, SPI configuration, audio codec setup, or bootloader. Do not flash it to an unspecified board.

## Source set

Compile `device/rio_device_port.cpp` together with `src/rio_app.cpp`, `src/rio_home.cpp`, `src/rio_tasks.cpp`, `src/rio_apps.cpp`, project image data and LVGL v9.4.0 at the pinned commit. Use the project `lv_conf.h` as the initial configuration. **Exclude `src/platform_host.cpp`**, which contains the host simulator entry point. Add `include/`, `src/`, `assets/` to include paths.

`include/rio_device_port.h` is the C-compatible application entry point. The caller (board BSP) owns the initialized panel, bus, DMA allocation, touch calibration, and UI task. The port creates the LVGL display at **466 × 466, RGB565, partial rendering, two externally supplied draw buffers**. With 20 lines and current alignment, each buffer is approximately 18.2 KiB (use the size API for exact bytes), total approximately 36.4 KiB. This is draw-buffer memory only, not total firmware heap or flash size. ESP32-S3 memory/performance remain to be measured on the actual display.

## Driver contract

1. Select and initialize the actual controller externally using its verified vendor driver. Do not turn on an unidentified panel.
2. Allocate two non-overlapping, LVGL-aligned buffers. Ensure their DMA accessibility and cache/coherency requirements independently of LVGL.
3. Register a flush callback receiving an inclusive rectangle, native RGB565 pixels, and byte stride. Driver may need byte swapping and coordinate offset conversion; it must not modify/retain LVGL pixels beyond the transfer lifetime.
4. For a **synchronous driver**, pass no wait callback. Flush must return only after pixels are consumed, or failure safely ends all access.
5. For an **asynchronous DMA driver**, flush starts one transfer and returns true once accepted. Wait must block until the DMA is completed OR safely aborted/drained, even if the result is false. The port calls LVGL flush-ready; neither driver callback nor ISR does so. The LVGL wait callback allows rendering another buffer while DMA consumes the previous one; final transfer is drained before each poll returns. A false flush return implies no DMA accesses remain. Never signal timeout while DMA still retains the buffer.
6. Touch supplies already-normalized 466 × 466 coordinates and pressed flag. Invalid/out-of-bounds samples release input. Touch callback may be omitted.
7. Poll with monotonic elapsed time around every 5–15 ms. Model/service/input updates use the same UI task. Hardware ISR or other RTOS tasks should enqueue events for that task, not call LVGL directly.
8. After hardware sleep, resynchronize real local time; long sleep gaps, alarms across reboot, persisted preferences and real alarm/speaker delivery require board-side integration. No real device sync, sample-rate, thermal or battery tests have been performed.

The port and application controller are currently singleton, with one successful initialization per firmware lifetime. Context and draw buffers remain valid until reboot. No shutdown/reinitialize API is exposed, because the app controller currently retains a native object tree.

## ESP-IDF or Arduino-style application outline

The following is an interface example, not a working panel driver. Symbols starting `board_` intentionally stand for user-supplied, verified hardware implementation. It does not choose any GPIO.

```cpp
#include "rio_device_port.h"

void start_watch_ui() {
    const uint32_t bytes = rio_device_buffer_bytes(RIO_DEVICE_DEFAULT_ROWS);

    RioDeviceConfig cfg = {};
    cfg.draw_a = board_allocate_draw_buffer(bytes);
    cfg.draw_b = board_allocate_draw_buffer(bytes);
    cfg.draw_bytes_each = bytes;

    cfg.flush = board_display_flush;
    cfg.wait = board_wait_dma;     // nullptr for synchronous transfer
    cfg.touch = board_read_touch;  // normalized to 466 × 466
    cfg.volume = board_set_volume; // optional, only applies volume/mute
    cfg.driver_ctx = board_context();

    cfg.service = board_agent_request; // optional, no direct API key in UI
    cfg.service_ctx = board_service_context();
    cfg.service_connected = false;
    cfg.demo = false;                     // real device starts offline

    if (!rio_device_init(&cfg)) {
        board_report_init_failure();     // handle safely; do not continue
    }
}

// Call from the same UI task. An actual BSP should check init succeeded.
void update_watch_ui(uint32_t monotonic_elapsed_ms) {
    board_dequeue_input_and_model_updates();
    if (monotonic_elapsed_ms <= 60000) rio_device_poll(monotonic_elapsed_ms);
    else rio_device_reconcile_elapsed(monotonic_elapsed_ms);
}
```

Board callbacks use the exact typedefs from `rio_device_port.h`. An ESP-IDF BSP can allocate buffers with the appropriate internal/DMA capability (for SPI or another hardware bus, check vendor constraints) and map completion to its own synchronization primitive. Arduino BSPs use the existing vendor display and touch driver; do not assume the Arduino library's color order or flush is synchronous.

The hardware input event loop calls `rio_app_input_crown_click()`, `rio_app_input_crown_turn(delta)`, `rio_app_input_plus()`, `rio_app_input_minus()`, or `rio_app_input_talk(pressed)` after debouncing and gesture interpretation. Volume/mute updates can also be consumed locally through the volume callback. The port never implements actual audio recording/playback or remote actions; service calls remain explicit requests to a separately authorized adapter.

## Testing

`tests/device_port_smoke.cpp` renders using LVGL with fake RAM-only display callbacks, exercises both sync and async transfer semantics, tests buffer overlap/size rejection, bounded polling, offline state, touch read failures, local volume and flush failure recovery. Fake asynchronous transfer checks that pixel data remain intact until the wait callback releases the buffer. This is a **host software test**, not ESP32 hardware verification.

## Supported target and build entry

The single maintained target is the [RTOS compile-only fixture](rtos/README.md).
Its hardware identity is pinned to [R31 main, R29 PPG, R32 crown](boards/rios_r31/README.md).
It is not a flashable board BSP. Older `device/esp32s3_compile_only` and
`device/esp32_gateway` examples are historical source, not alternative build targets.

From `software/`:

```bash
bash device/rtos/build-rtos.sh . build-rtos
```

```powershell
.\scripts\build_esp32s3.ps1
```

Both wrappers use the same verified source staging, checkout pin, ESP32 core
3.3.11, 16 MiB flash/QIO/OPI PSRAM and 4 MiB custom OTA slots. They produce
fresh input and build evidence when compilation succeeds. Do not upload the
resulting ELF or BIN to hardware. The simulator and host tests are not MCU
runtime measurements.
