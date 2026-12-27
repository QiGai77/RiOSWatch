#pragma once
#include <stdint.h>
/* Explicit opt-in, only on UI thread. All input strings copied into bounded private
 * storage. CA must be a PEM trust anchor, clock set from a trusted source first.
 * Supply an HTTPS origin only, e.g. https://rio.example:8443. Never use setInsecure. */
struct RioEspGatewayConfig {
 const char* ssid; const char* password; const char* https_origin; const char* ca_pem; const char* bearer_token;
};
/* Start a single dedicated network worker. No secrets printed or persisted.
 * Does not call UI functions from worker. Start after rio_app_init(false). */
bool rio_esp_gateway_start(const RioEspGatewayConfig& config);
void rio_esp_gateway_poll(); // from UI thread each frame, bounded nonblocking
void rio_esp_gateway_stop(); // UI thread: clears service immediately, no automatic retries after stop
