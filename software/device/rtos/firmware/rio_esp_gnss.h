#pragma once
#include "rio_fitness.h"
#include <stdint.h>
#include "rio_board_r33_map.h"
// Dedicated receiver UART (1 or 2), RX-only. Explicit reviewed pin and baud.
// Start only after requested Local GPS workout + local owner permission.
struct RioEspGnssConfig {int port,rx_pin;uint32_t baud;bool (*power)(void*,bool);void* ctx;};
// RX-only J6/G01 binding. Population and owner permission still required.
constexpr RioEspGnssConfig rio_r33_gnss_config(bool (*power)(void*,bool),void* ctx){return {rio_r33::gnss_uart,rio_r33::gnss_rx,rio_r33::gnss_baud,power,ctx};}
class RioEspGnss;
enum class RioGpsPoll:uint8_t {NoNew,Fix,Fault};
RioEspGnss* rio_esp_gnss_create(const RioEspGnssConfig&);
void rio_esp_gnss_destroy(RioEspGnss*); // only sensor worker drained
bool rio_esp_gnss_start(void*);
RioGpsPoll rio_esp_gnss_poll(void*,RioGpsFix*);
void rio_esp_gnss_stop(void*);
// Query only the most recent checked shutdown callback, not module current.
bool rio_esp_gnss_sleep_confirmed(RioEspGnss*);
