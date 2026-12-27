#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {RIO_VOICE_CAPTURE_MAX=720044,RIO_VOICE_PLAYBACK_MAX=2160000,RIO_VOICE_WORK_BYTES=65536,RIO_VOICE_TEXT_MAX=4096};
typedef enum {RIO_VOICE_IDLE,RIO_VOICE_LISTENING,RIO_VOICE_LIMIT_WAIT_RELEASE,RIO_VOICE_TRANSCRIBING,RIO_VOICE_PLANNING,RIO_VOICE_SPEAKING,RIO_VOICE_DONE,RIO_VOICE_CANCELLED,RIO_VOICE_ERROR} RioVoiceStatus;
typedef enum {RIO_VOICE_STARTED,RIO_VOICE_UNAVAILABLE,RIO_VOICE_BUSY,RIO_VOICE_STALE_TURN,RIO_VOICE_INVALID} RioVoiceStartResult;
typedef struct {uint32_t local_epoch,conversation_id,remote_epoch;RioVoiceStatus state;const char* status;const char* text;bool approval_pending;} RioVoiceEvent;
typedef bool (*RioVoiceCancelCheck)(void*);
typedef struct {const char* path;const char* content_type;const char* request_id;uint32_t remote_epoch;const uint8_t* body;size_t body_size;} RioVoiceHttpRequest;
typedef struct {uint8_t* data;size_t capacity,used;int status;char content_type[64],sha256[65];uint32_t sample_rate,channels,bits;} RioVoiceHttpResponse;
typedef bool (*RioVoiceHttp)(void*,const RioVoiceHttpRequest*,RioVoiceHttpResponse*,RioVoiceCancelCheck,void*);
typedef struct {
 void* ctx;
 bool (*capture_begin)(void*,uint32_t);int (*capture_read)(void*,int16_t*,size_t);void (*capture_end)(void*);
 bool (*playback_begin)(void*,uint32_t,size_t);bool (*playback_write)(void*,const int16_t*,size_t);void (*playback_end)(void*,bool);
 uint32_t (*now_ms)(void*);void (*event)(void*,const RioVoiceEvent*);
} RioVoiceBsp;
typedef struct {
 void* transport_ctx;RioVoiceHttp http;bool (*ready)(void*);bool (*sha256)(const uint8_t*,size_t,uint8_t out[32]);RioVoiceBsp bsp;
 uint32_t sample_rate,boot_nonce;const char* voice_id;uint8_t* audio;size_t audio_capacity;uint8_t* work;size_t work_capacity;
} RioVoiceConfig;
typedef struct RioVoice RioVoice;
RioVoice* rio_voice_create(const RioVoiceConfig*);
void rio_voice_destroy(RioVoice*); /* only idle, worker stopped */
RioVoiceStartResult rio_voice_ptt_start(RioVoice*,uint32_t local_epoch,uint32_t conversation_id,uint32_t remote_epoch);
bool rio_voice_ptt_release(RioVoice*,uint32_t local_epoch,uint32_t conversation_id);
bool rio_voice_stop(RioVoice*,uint32_t local_epoch,uint32_t conversation_id);
void rio_voice_worker_poll(RioVoice*); /* single worker only; UI commands are nonblocking */
bool rio_voice_busy(const RioVoice*);
#ifdef __cplusplus
}
#endif
