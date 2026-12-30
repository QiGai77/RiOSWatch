#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
enum {RIO_OTA_MANIFEST_BYTES=96,RIO_OTA_SIG_MAX=80,RIO_OTA_IMAGE_MAX=4u*1024u*1024u};
struct RioOtaManifest {char board[33];uint32_t build,image_bytes,secure_version;uint8_t image_sha256[32];};
struct RioOtaPolicy {const char* board;uint32_t installed_build,installed_secure_version,slot_bytes;};
using RioOtaVerifier=bool(*)(void*,const uint8_t*,size_t,const uint8_t*,size_t);
enum class RioOtaResult:uint8_t {Ready,InvalidManifest,WrongBoard,Rollback,TooLarge,BadSignature,NotAuthorized,BatteryLow,Busy,TransportError,ImageMismatch,FlashError,Cancelled,Unsupported,RebootPending,HealthCheckPending};
RioOtaResult rio_ota_accept(const uint8_t*,size_t,const uint8_t*,size_t,const RioOtaPolicy&,RioOtaVerifier,void*,bool local_confirm,bool battery_valid,uint8_t battery_pct,RioOtaManifest&);
bool rio_ota_release_path(const RioOtaManifest&,char*,size_t);
bool rio_ota_digest_equal(const uint8_t a[32],const uint8_t b[32]);

// Testable commit boundary shared by native fixtures and the ESP adapter.
// seal consumes the active write handle even when it fails. Selecting a
// verified inactive boot slot is the final operation; no automatic reboot.
struct RioOtaFinalizeOps {
    void* ctx;
    bool (*can_continue)(void*);
    void (*abort_write)(void*);
    bool (*seal)(void*);
    bool (*image_matches)(void*);
    bool (*select_boot)(void*);
};
bool rio_ota_power_ready(bool battery_valid, uint8_t battery_pct, bool before_erase);
RioOtaResult rio_ota_finalize(RioOtaResult stream_result, const RioOtaFinalizeOps&);

// Boot acceptance/rollback policy is shared with host tests. The target
// supplies only the platform operation; consent and health gate it here.
struct RioOtaSelfTest {bool display_ok,touch_or_keys_ok,storage_ok,rtc_ok,network_ok,ui_worker_ok;};
using RioOtaBootAction=bool(*)(void*);
RioOtaResult rio_ota_confirm_boot(bool pending,bool confirm,const RioOtaSelfTest&,RioOtaBootAction,void*);
RioOtaResult rio_ota_revert_boot(bool pending,bool possible,bool confirm,RioOtaBootAction,void*);
