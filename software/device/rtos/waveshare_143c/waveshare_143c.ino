#include <Arduino.h>
#include <nvs.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "src/app/rio_rtos_runtime.h"
#include "src/app/rio_voice_esp.h"
#include "src/app/rio_esp_board.h"
#include "src/app/rio_board_ws143c_map.h"
#include "src/app/rio_ws143c_bus.h"
#include "src/app/rio_ws143c_display.h"
#include "src/app/rio_ws143c_touch.h"
#include "src/app/rio_ws143c_audio.h"
#include "src/app/rio_ws143c_power.h"

#if __has_include("rios_local_secrets.h")
#include "rios_local_secrets.h"
#define RIO_HAS_LOCAL_SECRETS 1
#else
#define RIO_HAS_LOCAL_SECRETS 0
#endif

static_assert(rio_ws143c::flashable, "Waveshare 1.43C target must be flashable");
static_assert(rio_ws143c::lcd_width == RIO_W && rio_ws143c::lcd_height == RIO_H,
              "LVGL canvas must match 466x466 CO5300 panel");

namespace {
constexpr uint16_t DRAW_ROWS = 48;
uint8_t* draw_a = nullptr;
uint8_t* draw_b = nullptr;
int16_t utc_offset_min = 480;
RioWs143cButton boot_btn{};

struct NetConfig {
 char ssid[33]{};
 char password[65]{};
 char origin[160]{};
 char token[257]{};
 char ca[4096]{};
 bool valid = false;
};
NetConfig net_cfg{};

bool read_nvs_str(nvs_handle_t h, const char* key, char* dst, size_t cap) {
 size_t len = cap;
 return nvs_get_str(h, key, dst, &len) == ESP_OK && dst[0] != '\0';
}

void load_net_config() {
 nvs_handle_t h = 0;
 if (nvs_open("rios_net", NVS_READONLY, &h) == ESP_OK) {
  const bool ok = read_nvs_str(h, "ssid", net_cfg.ssid, sizeof(net_cfg.ssid)) &&
                  read_nvs_str(h, "pass", net_cfg.password, sizeof(net_cfg.password)) &&
                  read_nvs_str(h, "origin", net_cfg.origin, sizeof(net_cfg.origin)) &&
                  read_nvs_str(h, "token", net_cfg.token, sizeof(net_cfg.token)) &&
                  read_nvs_str(h, "ca", net_cfg.ca, sizeof(net_cfg.ca));
  int16_t off = 480;
  if (nvs_get_i16(h, "utc_off", &off) == ESP_OK) utc_offset_min = off;
  nvs_close(h);
  if (ok) { net_cfg.valid = true; return; }
 }
#if RIO_HAS_LOCAL_SECRETS
 strncpy(net_cfg.ssid, RIO_LOCAL_WIFI_SSID, sizeof(net_cfg.ssid) - 1);
 strncpy(net_cfg.password, RIO_LOCAL_WIFI_PASSWORD, sizeof(net_cfg.password) - 1);
 strncpy(net_cfg.origin, RIO_LOCAL_GATEWAY_URL, sizeof(net_cfg.origin) - 1);
 strncpy(net_cfg.token, RIO_LOCAL_GATEWAY_TOKEN, sizeof(net_cfg.token) - 1);
 strncpy(net_cfg.ca, RIO_LOCAL_GATEWAY_CA, sizeof(net_cfg.ca) - 1);
 utc_offset_min = RIO_LOCAL_UTC_OFFSET_MIN;
 net_cfg.valid = net_cfg.ssid[0] && net_cfg.origin[0] && net_cfg.token[0];
#endif
}

bool emit_button(void*, RioInputEvent ev) { return rio_rtos_post(ev); }

void button_task(void*) {
 rio_ws143c_button_init(&boot_btn);
 for (;;) {
  rio_ws143c_button_poll(&boot_btn, rio_ws143c_button_hw_pressed(), millis(), emit_button, nullptr);
  vTaskDelay(pdMS_TO_TICKS(5));
 }
}
} // namespace

void setup() {
 Serial.begin(115200);
 rio_ws143c_power_init();
 (void)rio_ws143c_bus_init();

 if (!rio_ws143c_display_init()) {
  Serial.println("ERR: CO5300 display init failed");
  return;
 }
 (void)rio_ws143c_touch_init();
 const bool audio_ok = rio_ws143c_audio_init();

 const size_t buf_bytes = rio_device_buffer_bytes(DRAW_ROWS);
 draw_a = static_cast<uint8_t*>(heap_caps_aligned_alloc(32, buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
 draw_b = static_cast<uint8_t*>(heap_caps_aligned_alloc(32, buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
 if (!draw_a || !draw_b) {
  Serial.println("ERR: PSRAM LVGL draw buffer alloc failed");
  return;
 }

 load_net_config();

 RioRtosConfig cfg{};
 cfg.device.draw_a = draw_a;
 cfg.device.draw_b = draw_b;
 cfg.device.draw_bytes_each = static_cast<uint32_t>(buf_bytes);
 cfg.device.flush = rio_ws143c_display_flush;
 cfg.device.wait = rio_ws143c_display_wait;
 cfg.device.touch = rio_ws143c_touch_read;
 cfg.device.demo = !net_cfg.valid;

 cfg.read_sensor = rio_ws143c_read_sensor;
 cfg.read_clock = rio_ws143c_clock_read;
 cfg.board_ctx = &utc_offset_min;
 cfg.load_settings = rio_esp_prefs_load;
 cfg.save_settings = rio_esp_prefs_save;
 cfg.panel_output = rio_ws143c_panel_output;
 cfg.idle_timeout_ms = 20000;
 cfg.enable_power_policy = true;
 cfg.power = RioPowerConfig{10000, 20000, 25000, 35, 15, false};

 if (net_cfg.valid) {
  cfg.enable_gateway = true;
  cfg.gateway = {net_cfg.ssid, net_cfg.password, net_cfg.origin, net_cfg.ca, net_cfg.token};

  if (audio_ok) {
   RioVoiceEspConfig vc{net_cfg.origin, net_cfg.ca, net_cfg.token};
   RioVoiceEsp* transport = rio_voice_esp_create(vc);
   if (transport) {
    uint8_t* audio_buf = nullptr;
    uint8_t* work_buf = nullptr;
    size_t audio_cap = 0;
    size_t work_cap = 0;
    if (rio_voice_esp_allocate(true, &audio_buf, &audio_cap, &work_buf, &work_cap)) {
     cfg.enable_voice = true;
     cfg.voice.audio = audio_buf;
     cfg.voice.audio_capacity = audio_cap;
     cfg.voice.work = work_buf;
     cfg.voice.work_capacity = work_cap;
     cfg.voice.transport_ctx = transport;
     cfg.voice.http = rio_voice_esp_http;
     cfg.voice.ready = rio_voice_esp_ready;
     cfg.voice.sha256 = rio_voice_esp_sha256;
     cfg.voice.sample_rate = 16000;
     cfg.voice.voice_id = "stella";
     cfg.voice.boot_nonce = esp_random();
     cfg.voice.bsp = rio_ws143c_audio_callbacks();
     cfg.device.volume = rio_ws143c_audio_volume;
    }
   }
  }
 }

 if (!rio_rtos_start(cfg)) {
  Serial.println("ERR: rio_rtos_start failed");
  return;
 }
 xTaskCreatePinnedToCore(button_task, "rio-btn", 2048, nullptr, 3, nullptr, 1);
}

void loop() { delay(1000); }
