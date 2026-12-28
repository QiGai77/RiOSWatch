#pragma once
#include <stdint.h>
/* Explicit opt-in, only on UI thread. All input strings copied into bounded private
 * storage. CA must be a PEM trust anchor, clock set from a trusted source first.
 * Supply an HTTPS origin only, e.g. https://rio.example:8443. Never use setInsecure. */
struct RioEspGatewayConfig {
 const char* ssid; const char* password; const char* https_origin; const char* ca_pem; const char* bearer_token;
};
/* Start dedicated network and chat workers. No secrets printed or persisted.
 * Does not call UI functions from worker. Start after rio_app_init(false). */
bool rio_esp_gateway_start(const RioEspGatewayConfig& config);
void rio_esp_gateway_poll(); // from UI thread each frame, bounded nonblocking
void rio_esp_gateway_stop(); // UI thread: clears service immediately, no automatic retries after stop

// UI-owned voice hook. It never executes TLS/capture inline; callback only enqueues/sets flags.
// action is a RioAction, connection_lost passes true; stop can arrive after app cleared turn.
using RioEspVoiceHook=bool(*)(int action,uint32_t local_epoch,uint32_t remote_epoch,uint32_t conversation,bool connection_lost,void* ctx);
void rio_esp_gateway_bind_voice(RioEspVoiceHook hook,void* ctx);

// UI-thread, best effort asynchronous cancellation of an original /v1/plan request.
bool rio_esp_gateway_cancel_plan(uint32_t remote_epoch,const char* rid);

// True until both asynchronous workers have released all buffers/network state.
bool rio_esp_gateway_worker_active();

// Worker-safe coalesced wake after a voice/typed plan returns. No UI or TLS inline.
void rio_esp_gateway_refresh();

// Notify gateway worker of display power state (screen-off slows polling to 5s).
void rio_esp_gateway_set_idle_mode(bool screen_off);
