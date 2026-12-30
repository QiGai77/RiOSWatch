#pragma once
#include "rio_app.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Native device port (LVGL v9.4), one UI-task-owned lifetime.
 * The board driver must initialize the actual panel/PMIC/touch elsewhere.
 * All supplied callbacks, polling, service updates, and app input calls use
 * the SAME owning thread/task. No callback may call back into LVGL. */

enum { RIO_DEVICE_DEFAULT_ROWS = 20 };
/* x/y inclusive, pixels in LVGL native RGB565 (host byte order);
 * row stride given explicitly. Pointer remains owned by LVGL. */
typedef bool (*RioDeviceFlush)(int32_t x1,int32_t y1,int32_t x2,int32_t y2,
                              const uint8_t* pixels,uint32_t stride_bytes,void* ctx);
/* If present, flush starts one transfer and returns true when accepted;
 * wait MUST block until the hardware no longer accesses the buffer, including
 * on error/cancel/timeout; false means failed but safe to reuse. Flush false
 * always means no transfer remains. Neither callback may call flush_ready.
 * If wait is null, flush itself MUST finish or safely abort before returning. */
typedef bool (*RioDeviceWait)(void* ctx);
/* Return true for a valid sample, including a confirmed release (*pressed=false).
 * False or out-of-range coordinates cancel the active touch without a click.
 * Contacts are ignored until a subsequent valid release; a bus error is
 * not evidence that the finger was lifted. Coordinates use RiOS logical 466x466; the Waveshare BSP maps 412x412 physical touch. */
typedef bool (*RioDeviceTouch)(int32_t* x,int32_t* y,bool* pressed,void* ctx);
typedef void (*RioDeviceVolume)(uint8_t volume,bool muted,void* ctx);
typedef void (*RioDeviceRounder)(int32_t* x1,int32_t* y1,int32_t* x2,int32_t* y2,void* ctx);

typedef struct {
 void* draw_a;
 void* draw_b;
 uint32_t draw_bytes_each;
 RioDeviceFlush flush;
 RioDeviceWait wait;
 RioDeviceTouch touch;
 RioDeviceVolume volume;
 void* driver_ctx;
 RioServiceHook service;
 void* service_ctx;
 bool service_connected;
 bool demo;
 uint8_t profile; // RioDeviceProfile, zero is reference fixture
 RioDeviceRounder rounder;
} RioDeviceConfig;

typedef struct {
 uint32_t completed_flushes;
 uint32_t failed_flushes;
 bool initialized;
 bool transfer_pending;
} RioDeviceStats;

/* Size including LVGL alignment and full rows for each of TWO buffers.
 * Returns 0 for rows outside 1..RIO_H. Driver controls DMA/PSRAM capability. */
uint32_t rio_device_buffer_bytes(uint16_t rows);
bool rio_device_init(const RioDeviceConfig* cfg);
/* Poll with actual monotonic elapsed ms, recommended cadence 5..15ms.
 * Long deep-sleep gaps require clock/timer reconciliation by platform.
 * Returns false for uninitialized/reentrant use or elapsed_ms > 60000. */
bool rio_device_poll(uint32_t elapsed_ms);
/* Reconcile a known long monotonic scheduling gap without discarding elapsed
 * app time or replaying a touch held before the gap. LVGL time advancement
 * remains bounded; cold boot/deep sleep still requires a trusted RTC. */
bool rio_device_reconcile_elapsed(uint32_t elapsed_ms);
void rio_device_set_service(RioServiceHook hook,void* ctx,bool connected);
RioDeviceStats rio_device_stats(void);
/* No teardown/reinit API: current application controller is a singleton.
 * Keep config contexts and buffers alive until MCU restart. */
#ifdef __cplusplus
}
#endif
