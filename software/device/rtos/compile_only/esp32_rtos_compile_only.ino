#include <Arduino.h>
#include "src/app/rio_rtos_runtime.h"
#include "src/app/rio_voice_esp.h"
#include "src/app/rio_esp_board.h"
#include "src/app/rio_esp_ble.h"
#include "src/app/rio_esp_ota.h"
#include "src/app/rio_esp_power.h"
#include "src/app/rio_esp_gnss.h"
#include "src/app/rio_r30_wire.h"
#include "src/app/rio_ppg_wire.h"
#include "src/app/rio_esp_fitness_store.h"
#include "src/app/rio_sensor_hub.h"
// Verify the board-specific value-only bindings without starting any hardware.
static_assert(rio_r33_input_pins().crown==4 && rio_r33_input_pins().encoder_a==38);
static_assert(rio_r33_gnss_config(nullptr,nullptr).rx_pin==44 && rio_r33_gnss_config(nullptr,nullptr).port==2);
static_assert(rio_r33_audio_pins(16,nullptr,nullptr).mic_bclk==6 && rio_r33_audio_pins(16,nullptr,nullptr).spk_data==17);
static_assert(!rio_r33::flashable);
// Compiler/linker fixture. Empty pins, no real hardware, no credentials. DO NOT FLASH.
volatile bool link_only=false;
volatile int fixture_pin=-1;
const char* volatile fixture_text="";
alignas(32) static uint8_t a[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
alignas(32) static uint8_t b[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
static bool flush(int32_t,int32_t,int32_t,int32_t,const uint8_t*,uint32_t,void*){return true;}
static bool touch(int32_t*x,int32_t*y,bool*p,void*){*x=*y=0;*p=false;return true;}
static bool panel(void*,bool,uint8_t){return false;}
static bool alert(void*,bool,bool){return false;}
static bool sensor(void*,RioSensorSample* s){*s={false,255,false,{}};return true;}
static bool trusted(void*){return false;}
static bool battery(void*,uint8_t*){return false;}
static bool gnss_power(void*,bool){return false;}
static void display(void*,const char*,const char*){}
static RioEspInputs io{};
static RioEspClockConfig clock_cfg{480,trusted,nullptr};
void setup(){
 // Accidentally uploading this linker fixture must not initialize mock or physical hardware.
 if(!link_only)return;
 RioRtosConfig c{};c.device.draw_a=a;c.device.draw_b=b;c.device.draw_bytes_each=sizeof a;c.device.flush=flush;c.device.touch=touch;c.device.demo=false;c.read_sensor=sensor;
 if(link_only){ // link real hardware APIs without inventing PINs or actually starting them.
   c.read_clock=rio_esp_clock_read;c.board_ctx=&clock_cfg;c.load_settings=rio_esp_prefs_load;c.save_settings=rio_esp_prefs_save;c.panel_output=panel;c.alert_output=alert;
   RioEspInputPins pins{fixture_pin,fixture_pin,fixture_pin,fixture_pin,fixture_pin,true};RioBoardInputConfig input_cfg{};
   rio_esp_inputs_init(&io,pins,input_cfg);rio_esp_inputs_poll(&io,millis(),nullptr);rio_esp_inputs_end(&io);
   rio_esp_ble_begin(link_only,display,nullptr);rio_esp_ble_poll();rio_esp_ble_cancel();char ssid[33],password[65];rio_esp_ble_take_wifi(ssid,password);
   // Link V3 system APIs without network, flash, or unspecified pin operations.
   RioEspOtaConfig ota{fixture_text,fixture_text,fixture_text,fixture_text,1,trusted,battery,trusted,nullptr,nullptr,nullptr};
   uint8_t manifest[RIO_OTA_MANIFEST_BYTES]{},sig[RIO_OTA_SIG_MAX]{};rio_esp_ota_install(ota,link_only,manifest,sizeof manifest,sig,sizeof sig);
   RioOtaSelfTest self{};rio_esp_ota_pending_verify();rio_esp_ota_boot_health(link_only,self);rio_esp_ota_rollback(false);
   RioEspSleepConfig sl{};sl.peripherals_quiescent=trusted;sl.network_disconnected=trusted;sl.alarm_wake_checked=trusted;rio_esp_sleep(false,false,sl);rio_esp_wake_cause();
   c.enable_power_policy=link_only;c.power.aod_enabled=link_only;c.load_fitness=rio_esp_fitness_load;c.save_fitness=rio_esp_fitness_save;
   // Link R30 Wire adapter with explicitly uninitialized bus/no mutex.
   // No real bus, pin assignment or population qualification in fixture.
   RioR30WireContext r30_bus{&Wire,nullptr,0,50,false};
   RioR30Power r30_power(r30_bus.backend(),{false,false});
   (void)r30_power.initialize();
   // PPG is also unpopulated and lacks a calibrated/contact motion gate.
   RioPpgWireContext ppg_bus{&r30_bus};
   RioPpg ppg({ppg_bus.backend(),false,{},nullptr,nullptr});
   RioAcquiredSensors unavailable{};
   (void)ppg.acquire(millis(),false,&unavailable);

   RioEspGnssConfig gc{2,fixture_pin,9600,gnss_power,nullptr};auto* gps=rio_esp_gnss_create(gc);
   if(gps){c.gps_sources=RIO_GPS_LOCAL;c.gps_ctx=gps;c.gps_start=rio_esp_gnss_start;c.gps_poll=rio_esp_gnss_poll;c.gps_stop=rio_esp_gnss_stop;}
   RioSensorHubConfig sensor_cfg{};RioLocalSensors actual{};rio_sensor_hub_read(sensor_cfg,millis(),false,actual);
   c.enable_gateway=true;c.enable_voice=true;
   RioVoiceEspConfig vc{fixture_text,fixture_text,fixture_text};auto* transport=rio_voice_esp_create(vc);
   RioEspI2sConfig audio{fixture_pin,fixture_pin,fixture_pin,fixture_pin,fixture_pin,fixture_pin,false,16,nullptr,nullptr};auto* sound=rio_esp_i2s_create(audio);
   if(transport&&sound){
     c.voice.transport_ctx=transport;c.voice.http=rio_voice_esp_http;c.voice.ready=rio_voice_esp_ready;c.voice.sha256=rio_voice_esp_sha256;c.voice.sample_rate=16000;c.voice.voice_id="stella";
     c.voice.boot_nonce=1;c.voice.bsp=rio_esp_i2s_callbacks(sound);c.device.volume=rio_esp_i2s_volume;c.device.driver_ctx=sound;
     rio_voice_esp_allocate(true,&c.voice.audio,&c.voice.audio_capacity,&c.voice.work,&c.voice.work_capacity);
   }
 }
 rio_rtos_start(c);
}
void loop(){delay(1000);}
