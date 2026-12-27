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
