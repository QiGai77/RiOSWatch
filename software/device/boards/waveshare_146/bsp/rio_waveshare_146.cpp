#include "rio_compact_visual.h"
#include "rio_waveshare_146.h"
#include "rio_waveshare_scale.h"
#include "rio_waveshare_touch.h"
#include "rio_waveshare_peripherals.h"
#include "rio_waveshare_diagnostics.h"
#include "rio_rtos_runtime.h"
#include "rio_esp_board.h"
#include "rio_voice_esp.h"
#include "rio_esp_fitness_store.h"
#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <Preferences.h>
#include <SD_MMC.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <atomic>
#include <cstdio>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <freertos/semphr.h>
#include <time.h>
#include <cstring>
#include "esp_lcd_spd2010.h"
namespace {
using namespace rio_ws146;
constexpr size_t dma_bytes=physical*RIO_DEVICE_DEFAULT_ROWS*2;
esp_lcd_panel_handle_t panel=nullptr;
SemaphoreHandle_t completed=nullptr;
SemaphoreHandle_t i2c_mutex=nullptr;
bool imu_available=false;
uint8_t* dma=nullptr;
alignas(32) uint8_t draw_a[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
alignas(32) uint8_t draw_b[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
RioBoardConditioner keys{};
PowerKeyWake power_wake{};
RioEspI2s* sound=nullptr;
RioEspClockConfig clock_cfg{480,[](void*){return time(nullptr)>=1704067200;},nullptr};
String ssid,password,origin,token,ca;
bool running=false;bool pen_down=false;
// UI task owns these flags; the DMA scratch buffer is never reused after a fault.
std::atomic<bool> display_fault{false};
bool screen_awake=true,wake_touch_blocked=false;
std::atomic<uint32_t> display_flushes{0},display_errors{0},touch_reports{0},last_battery_mv{0},last_battery_ms{0};
bool sd_mounted_at_boot=false;uint64_t sd_bytes_at_boot=0;
DiagnosticCommand diag_command{};
uint32_t last_diagnostic=0;bool diagnostic_sent=false;
RtcSyncRequest rtc_sync_pending{};
std::atomic<int16_t> phone_offset{480};
constexpr size_t max_tracks=32;
RioLocalTrack tracks[max_tracks]{};
char track_paths[max_tracks][112]{},track_titles[max_tracks][81]{};
size_t track_count=0;
constexpr size_t pack_bytes=6555899;
const esp_partition_t* pack=nullptr;
constexpr uint8_t pack_sha[32]={0xf3,0xd4,0x9,0xe7,0x96,0x83,0x9,0xb,0xaf,0x55,0x5a,0x26,0x96,0x58,0xf4,0x13,0x32,0x7e,0x3a,0xab,0x4d,0xc8,0x49,0x9e,0x13,0xc7,0xa3,0xe8,0xa8,0xac,0x24,0x90};
bool asset_read(uint32_t pos,uint8_t* dst,size_t n,void*){
 return pack&&pos<=pack_bytes&&n<=pack_bytes-pos&&esp_partition_read(pack,pos,dst,n)==ESP_OK;
}
bool validate_assets(){
 pack=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,(esp_partition_subtype_t)0x40,"rio_assets");
 if(!pack||pack->size<pack_bytes)return false;
 uint8_t block[4096],sum[32];mbedtls_sha256_context h;mbedtls_sha256_init(&h);
 bool ok=mbedtls_sha256_starts(&h,0)==0;
 for(size_t i=0;ok&&i<pack_bytes;i+=sizeof block){
  size_t n=pack_bytes-i<sizeof block?pack_bytes-i:sizeof block;
  ok=esp_partition_read(pack,i,block,n)==ESP_OK&&mbedtls_sha256_update(&h,block,n)==0;
 }
 ok=ok&&mbedtls_sha256_finish(&h,sum)==0&&!memcmp(sum,pack_sha,32);
 mbedtls_sha256_free(&h);if(!ok)pack=nullptr;return ok;
}
bool i2c_read(uint8_t address,const uint8_t* reg,size_t rlen,uint8_t* out,size_t n){
 Wire.beginTransmission(address);
 if(Wire.write(reg,rlen)!=rlen||Wire.endTransmission(true)!=0)return false;
 if(Wire.requestFrom(address,n)!=n)return false;
 for(size_t i=0;i<n;++i){int v=Wire.read();if(v<0)return false;out[i]=uint8_t(v);}
 return true;
}
bool i2c_write(uint8_t address,const uint8_t* p,size_t n){
 Wire.beginTransmission(address);bool ok=Wire.write(p,n)==n;return Wire.endTransmission(true)==0&&ok;
}
struct BusLock {
 bool held=false;
 explicit BusLock(uint32_t wait_ms=50){held=i2c_mutex&&xSemaphoreTake(i2c_mutex,pdMS_TO_TICKS(wait_ms))==pdTRUE;}
 ~BusLock(){if(held)xSemaphoreGive(i2c_mutex);}
};
bool rtc_read_locked(bool require_marker,int64_t& seconds){
 uint8_t reg=0,control=0,marker=0,r[7]{};
 if(!i2c_read(rtc,&reg,1,&control,1))return false;
 reg=3;if(require_marker&&!i2c_read(rtc,&reg,1,&marker,1))return false;
 reg=4;if(!i2c_read(rtc,&reg,1,r,sizeof r))return false;
 return require_marker?rtc_trusted(marker,control,r,seconds):decode_rtc(control,r,seconds);
}
void restore_rtc(){
 BusLock lock;int64_t seconds=0;
 if(!lock.held||!rtc_read_locked(true,seconds))return;
 timeval tv{time_t(seconds),0};
 if(settimeofday(&tv,nullptr)==0)Serial.println("RiOS: board RTC restored UTC");
}
// SNTP callback does not touch the I2C bus or NVS.
void ntp_synced(struct timeval*){rtc_sync_pending.request();}
bool write_rtc_locked(int64_t seconds){
 uint8_t r[7]{},reg=0,control=0;
 if(!encode_rtc(seconds,r)||!i2c_read(rtc,&reg,1,&control,1))return false;
 const uint8_t invalidate[]={3,0};
 if(!i2c_write(rtc,invalidate,sizeof invalidate))return false;
 // Preserve unrelated control bits, select 24h/running and vendor 12.5 pF load.
 const uint8_t cfg[]={0,uint8_t((control&~0xa2u)|1u)};
 if(!i2c_write(rtc,cfg,sizeof cfg))return false;
 uint8_t tx[8]={4};memcpy(tx+1,r,sizeof r);
 if(!i2c_write(rtc,tx,sizeof tx))return false;
 int64_t got=0;
 if(!rtc_read_locked(false,got)||got<seconds||got-seconds>2)return false;
 const uint8_t mark[]={3,rtc_utc_tag};
 if(!i2c_write(rtc,mark,sizeof mark))return false;
 return rtc_read_locked(true,got)&&got>=seconds&&got-seconds<=2;
}
bool set_companion_clock(int64_t utc,int16_t offset){
 BusLock lock;
 if(!lock.held||!write_rtc_locked(utc))return false;
 timeval tv{time_t(utc),0};if(settimeofday(&tv,nullptr)!=0)return false;
 phone_offset=offset;
 Preferences p;if(!p.begin("rio_connect",false,"rio_cfg"))return false;
 bool ok=p.putShort("clock_offset",offset)==sizeof(int16_t);p.end();return ok;
}
bool read_clock(void* ctx,RioUtcSample* s){
 uint32_t now=millis();
 if(rtc_sync_pending.begin(now)){
  BusLock lock;
  const bool ok=lock.held&&write_rtc_locked(time(nullptr));
  rtc_sync_pending.complete(ok);
  if(ok)Serial.println("RiOS: board RTC synchronized to NTP");
 }
 bool ok=rio_esp_clock_read(ctx,s);if(ok)s->offset_minutes=phone_offset.load();return ok;
}
void mount_music(){
 // Schematic: TF CLK=14, CMD=17, D0=16, D3 via expander P2 already high.
 // Native SDMMC 1-bit, no format-on-failure and no file writes.
 if(!SD_MMC.setPins(sd_sck,sd_mosi,sd_miso,-1,-1,-1)||
    !SD_MMC.begin("/sdcard",true,false)){
  Serial.println("RiOS: TF card absent or mount failed (not formatted)");return;
 }
 if(SD_MMC.cardType()==CARD_NONE){SD_MMC.end();return;}
 sd_mounted_at_boot=true;sd_bytes_at_boot=SD_MMC.totalBytes();
 Serial.printf("RiOS: TF mounted, %llu bytes\n",(unsigned long long)sd_bytes_at_boot);
 File dir=SD_MMC.open("/rios/music",FILE_READ);
 if(!dir||!dir.isDirectory())return;
 for(unsigned scanned=0;scanned<128&&track_count<max_tracks;scanned++){
  File file=dir.openNextFile(FILE_READ);if(!file)break;
  const char* name=file.name();
  if(!file.isDirectory()&&supported_music_name(name)){
   uint8_t h[44]{};
   if(file.read(h,sizeof h)==sizeof h&&supported_music_header(h,file.size())){
    auto& path=track_paths[track_count];auto& title=track_titles[track_count];
    int n=snprintf(path,sizeof path,"/sdcard/rios/music/%s",name);
    if(n>0&&size_t(n)<sizeof path){
     memcpy(title,name,strlen(name)-4);title[strlen(name)-4]=0;
     tracks[track_count]={path,title,"microSD",nullptr,nullptr,0};++track_count;
    }
   }
  }
  file.close();
 }
 dir.close();
 Serial.printf("RiOS: %u supported local WAV tracks\n",unsigned(track_count));
}
bool init_imu(){
 // Vendor QMI8658 address and register contract; verify chip identity first.
 uint8_t reg=0,id=0;if(!i2c_read(imu,&reg,1,&id,1)||id!=0x05)return false;
 reg=2;uint8_t ctrl=0;if(!i2c_read(imu,&reg,1,&ctrl,1))return false;
 const uint8_t writes[][2]={{8,0},{2,uint8_t((ctrl&0xfe)|0x40)},{3,0x17},{4,0x27},{7,0},{8,0x43}};
 for(auto& pair:writes)if(!i2c_write(imu,pair,2))return false;
 delay(25);return true;
}
bool reset_devices(){
 uint8_t r=1,out=0,cfg=0; if(!i2c_read(expander,&r,1,&out,1))return false;
 r=3;if(!i2c_read(expander,&r,1,&cfg,1))return false;
 // Keep all unrelated expander pins untouched; hold SD CS high.
 uint8_t data[]={1,uint8_t((out|4)&~3)};if(!i2c_write(expander,data,2))return false;
 uint8_t dir[]={3,uint8_t(cfg&~7)};if(!i2c_write(expander,dir,2))return false;
 delay(50);data[1]|=3;if(!i2c_write(expander,data,2))return false;delay(50);return true;
}
bool transfer_done(esp_lcd_panel_io_handle_t,esp_lcd_panel_io_event_data_t*,void*){
 BaseType_t wake=pdFALSE;xSemaphoreGiveFromISR(completed,&wake);return wake==pdTRUE;
}
bool init_display(){
 if(!ledcAttach(backlight,20000,10))return false;ledcWrite(backlight,0);
 completed=xSemaphoreCreateBinary();dma=(uint8_t*)heap_caps_malloc(dma_bytes,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
 if(!completed||!dma)return false;
 spi_bus_config_t bus{};bus.data0_io_num=lcd_d0;bus.data1_io_num=lcd_d1;bus.data2_io_num=lcd_d2;bus.data3_io_num=lcd_d3;
 bus.data4_io_num=bus.data5_io_num=bus.data6_io_num=bus.data7_io_num=-1;bus.sclk_io_num=lcd_sck;
 bus.max_transfer_sz=dma_bytes;bus.flags=SPICOMMON_BUSFLAG_MASTER;
 if(spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO)!=ESP_OK)return false;
 esp_lcd_panel_io_spi_config_t io{};io.cs_gpio_num=lcd_cs;io.dc_gpio_num=-1;io.spi_mode=3;io.pclk_hz=40000000;
 io.trans_queue_depth=1;io.on_color_trans_done=transfer_done;io.lcd_cmd_bits=32;io.lcd_param_bits=8;io.flags.quad_mode=1;
 esp_lcd_panel_io_handle_t handle=nullptr;
 if(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,&io,&handle)!=ESP_OK)return false;
 spd2010_vendor_config_t vendor{};vendor.flags.use_qspi_interface=1;
 esp_lcd_panel_dev_config_t config{};config.reset_gpio_num=-1;config.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB;
 config.data_endian=LCD_RGB_DATA_ENDIAN_BIG;config.bits_per_pixel=16;config.vendor_config=&vendor;
 return esp_lcd_new_panel_spd2010(handle,&config,&panel)==ESP_OK&&esp_lcd_panel_reset(panel)==ESP_OK&&esp_lcd_panel_init(panel)==ESP_OK&&esp_lcd_panel_disp_on_off(panel,true)==ESP_OK;
}
void round_area(int32_t* x1,int32_t*,int32_t* x2,int32_t*,void*){
 if(x1&&x2)align_logical_x(*x1,*x2);
}
bool flush(int32_t x1,int32_t y1,int32_t x2,int32_t y2,const uint8_t* p,uint32_t stride,void*){
 if(display_fault.load())return false;
 int l=edge(x1),r=edge(x2+1),t=edge(y1),b=edge(y2+1);
 if(l==r||t==b)return true;
 if((l&3)||(r&3)){display_errors++;return false;}
 if(!raster(x1,y1,x2,y2,p,stride,dma,dma_bytes)){display_errors++;return false;}
 if(esp_lcd_panel_draw_bitmap(panel,l,t,r,b,dma)!=ESP_OK){display_errors++;display_fault=true;ledcWrite(backlight,0);return false;}
 // DMA uses a separate scratch buffer, not LVGL's source. If completion is
 // lost, latch a fault and never touch the possibly owned scratch buffer again.
 if(xSemaphoreTake(completed,pdMS_TO_TICKS(250))==pdTRUE){display_flushes++;return true;}
 display_errors++;display_fault=true;ledcWrite(backlight,0);
 Serial.println("RiOS: display DMA completion timed out; reboot required");
 return false;
}
bool touch_read(uint16_t reg,uint8_t* p,size_t n){
 uint8_t a[]={uint8_t(reg>>8),uint8_t(reg)};bool ok=i2c_read(touch,a,2,p,n);delayMicroseconds(200);return ok;
}
bool command(uint8_t reg,uint8_t arg){
 uint8_t tx[]={reg,0,arg,0};bool ok=i2c_write(touch,tx,4);delayMicroseconds(200);return ok;
}
bool pointer(int32_t* x,int32_t* y,bool* pressed,void*){
 if(display_fault)return false;
 BusLock lock;if(!lock.held)return false;
 uint8_t st[4]{};if(!touch_read(0x2000,st,4))return false;
 const unsigned len=unsigned(st[2])|(unsigned(st[3])<<8);
 if(st[1]&0x40){command(2,1);command(4,1);return false;}
 if(st[1]&0x20){command(0x50,0);command(0x46,0);command(2,1);return false;}
 if((st[1]&8)&&!len){if(!command(2,1))return false;*pressed=pen_down;return !wake_touch_blocked;}
 if(!(st[0]&3)){if((st[0]&8)&&!command(2,1))return false;*pressed=pen_down;return !wake_touch_blocked;}
 if(len<4||len>64)return false;
 uint8_t data[64]{};if(!touch_read(0x0003,data,len))return false;
 const auto sample=decode_touch_report(st[0],data,len);
 // A bounded drain of follow-up reports; errors cancel touch, never approve a click.
 bool done=false;
 for(unsigned k=0;k<5;++k){
  uint8_t h[8]{};if(!touch_read(0xfc02,h,8))return false;
  if(h[5]==0x82){done=command(2,1);break;}
  unsigned n=unsigned(h[2])|(unsigned(h[3])<<8);
  if(h[5]!=0||!n||n>sizeof data||!touch_read(0x0003,data,n))return false;
 }
 if(!done||sample.report==TouchReport::Fault)return false;
 // The wire gesture packet contains no trustworthy release coordinate.
 // Cancel an active UI gesture instead of synthesizing a click; next
 // idle poll or explicit point lift can restore normal input.
 if(sample.report==TouchReport::Gesture){pen_down=false;wake_touch_blocked=false;return false;}
 const bool contact=sample.report==TouchReport::Contact;const int px=sample.x,py=sample.y;
 if(contact&&!inside_panel(px,py))return false;
 pen_down=contact;*pressed=contact;
 if(contact){
  touch_reports++;
  // Wake on actual fresh contacts, including activity while already awake.
  rio_rtos_board_emit(nullptr,{RioBoardEvent::Wake,0});
  if(!screen_awake)wake_touch_blocked=true;
  if(wake_touch_blocked)return false; // quarantine this entire wake gesture
  *x=touch_coord(px);*y=touch_coord(py);
 }else wake_touch_blocked=false;
 return true;
}
bool panel_output(void*,bool awake,uint8_t brightness){
 if(display_fault)return false;
 if(awake&&!screen_awake&&panel&&esp_lcd_panel_disp_on_off(panel,true)!=ESP_OK){display_errors++;return false;}
 bool ok=ledcWrite(backlight,awake?unsigned(brightness)*1023/100:0);
 if(!ok)return false;
 if(!awake&&screen_awake&&panel&&esp_lcd_panel_disp_on_off(panel,false)!=ESP_OK){display_errors++;return false;}
 screen_awake=awake;return true;
}
void volume(uint8_t v,bool m,void*){if(sound)rio_esp_i2s_volume(v,m,sound);}
bool read_accel_locked(float& x,float& y,float& z){
 uint8_t reg=0x35,b[6]{};
 if(!i2c_read(imu,&reg,1,b,sizeof b))return false;
 auto g=[&](int i){return float(int16_t(uint16_t(b[i])|(uint16_t(b[i+1])<<8)))/8192.0f;};
 x=g(0);y=g(2);z=g(4);return true;
}
bool read_sensor(void*,RioSensorSample* s){
 *s={}; // Sensor polling is not a user wake event.
 // Vendor divider 3x / calibration. Voltage only, no invented SoC percent.
 uint32_t adc[5]{};for(auto& sample:adc)sample=analogReadMilliVolts(battery_adc);
 for(unsigned i=1;i<5;i++){uint32_t x=adc[i];unsigned j=i;while(j&&adc[j-1]>x){adc[j]=adc[j-1];--j;}adc[j]=x;}
 unsigned mv=unsigned(uint64_t(adc[2])*300000u/99048u);
 if(mv>=2500&&mv<=4400){s->battery_mv=uint16_t(mv);s->local.battery_mv=uint16_t(mv);s->local.valid|=RIO_SENSOR_VOLTAGE;}
 last_battery_mv.store(s->local.battery_mv,std::memory_order_relaxed);
 last_battery_ms.store(millis(),std::memory_order_release);
 if(imu_available){
  BusLock lock;if(lock.held){
   if(read_accel_locked(s->local.accel_x_g,s->local.accel_y_g,s->local.accel_z_g))s->local.valid|=RIO_SENSOR_ACCEL;
  }
 }
 return true;
}
void poll_diagnostics(){
 // USB CDC only, bounded input and output. No flash, NVS, SD writes, credentials,
 // network requests, playback, shutdown or arbitrary commands.
 bool requested=false;
 for(unsigned n=0;n<32&&Serial.available()>0;n++){
  int ch=Serial.read();if(ch>=0&&diag_command.feed(char(ch)))requested=true;
 }
 uint32_t now=millis();
 if(!requested||(diagnostic_sent&&now-last_diagnostic<1000))return;
 diagnostic_sent=true;last_diagnostic=now;
 const auto r=rio_rtos_stats();
 Diagnostics d{};
 d.uptime_ms=now;d.runtime_ready=r.initialized&&!r.shutting_down;
 d.display_flushes=display_flushes.load();d.display_errors=display_errors.load();d.display_fault=display_fault.load();
 d.touch_reports=touch_reports.load();d.sensor_samples=r.sensor_samples;
 d.boot_down=digitalRead(boot)==LOW;d.pwr_down=digitalRead(power_key)==LOW;
 d.imu_initialized=imu_available;
 {
  BusLock lock(0);if(lock.held){
   int64_t utc=0;d.rtc_checked=true;d.rtc_valid=rtc_read_locked(true,utc);
   if(imu_available){float x=0,y=0,z=0;d.imu_checked=true;d.imu_valid=read_accel_locked(x,y,z);}
  }
 }
 if(now-last_battery_ms.load(std::memory_order_acquire)<=5000)d.battery_mv=uint16_t(last_battery_mv.load(std::memory_order_relaxed));
 d.sd_mounted_at_boot=sd_mounted_at_boot;d.sd_bytes_at_boot=sd_bytes_at_boot;d.wav_tracks=uint8_t(track_count);
 d.audio_configured=sound!=nullptr;d.alert_configured=r.alert_available;
 d.gateway_worker_started=r.gateway_started;d.voice_configured=r.voice_available;
 d.ui_overruns=r.ui_overruns;
 d.dropped_inputs=r.dropped_inputs;
 d.ui_stack=r.ui_stack_free_bytes;
 d.voice_stack=r.voice_stack_free_bytes;
 d.sensor_stack=r.sensor_stack_free_bytes;
 multi_heap_info_t info{};
 heap_caps_get_info(&info,MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
 d.internal_free=info.total_free_bytes;
 d.internal_min=info.minimum_free_bytes;
 d.internal_largest=info.largest_free_block;
 d.psram_free=heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
 char msg[diagnostic_capacity];if(diagnostic_json(d,msg,sizeof msg)){Serial.print("RIO_SELFTEST ");Serial.println(msg);}
}
}
bool rio_waveshare_start(){
 static_assert(RIO_W==rio_ws146::logical&&RIO_H==rio_ws146::logical);
 // Vendor power latch only while its physical power key is held at startup.
 pinMode(power_key,INPUT);pinMode(power_hold,OUTPUT);digitalWrite(power_hold,digitalRead(power_key)==LOW?HIGH:LOW);
 // Preserve the physical latch before the bounded visual-arena bootstrap.
 if(!rio_compact_visual_init())return false;
 pinMode(boot,INPUT_PULLUP);pinMode(touch_int,INPUT_PULLUP);
 analogReadResolution(12);
 if(!Wire.begin(i2c_sda,i2c_scl,100000))return false;Wire.setTimeOut(40);
 i2c_mutex=xSemaphoreCreateMutex();if(!i2c_mutex)return false;
 if(!reset_devices()||!init_display())return false;
 imu_available=init_imu();
 restore_rtc();
 {Preferences p;if(p.begin("rio_connect",true,"rio_cfg")){int16_t offset=p.getShort("clock_offset",480);if(offset>=-720&&offset<=840)phone_offset=offset;p.end();}}
 mount_music();
 RioBoardInputConfig input{};input.shake_wake=imu_available;input.raise_wake=false; // raise-axis orientation still requires a physical calibration
 if(!rio_board_conditioner_init(&keys,input))return false;
 RioRtosConfig c{};c.device.draw_a=draw_a;c.device.draw_b=draw_b;c.device.draw_bytes_each=sizeof draw_a;
 c.device.flush=flush;c.device.touch=pointer;c.device.volume=volume;c.device.demo=false;c.device.profile=RIO_PROFILE_WAVESHARE_146;c.device.rounder=round_area;
 c.read_sensor=read_sensor;c.read_clock=read_clock;c.board_ctx=&clock_cfg;c.companion_clock_set=set_companion_clock;
 c.idle_timeout_ms=30000; // fallback blanking, not ESP deep sleep
 // Use the existing runtime power policy so an idle LCD is not polled
 // at the active 10 ms UI cadence. IPS backlight off, no fake AOD or deep sleep.
 c.enable_power_policy=true;
 c.power={15000,30000,30000,25,8,false};
 c.load_settings=rio_esp_prefs_load;c.save_settings=rio_esp_prefs_save;c.panel_output=panel_output;
 c.load_fitness=rio_esp_fitness_load;c.save_fitness=rio_esp_fitness_save;
 if(validate_assets()){c.svg_asset_read=asset_read;c.svg_asset_bytes=pack_bytes;}
 // Owner-provisioned NVS; no network or voice if any credential is missing.
 Preferences prefs;
 if(prefs.begin("rios_ws146",true,"rio_cfg")){
  ssid=prefs.getString("ssid");password=prefs.getString("wifi_pass");origin=prefs.getString("origin");
  token=prefs.getString("token");ca=prefs.getString("ca");prefs.end();
 }
 // Speaker may be used offline; voice transport remains separately authorized.
 RioEspI2sConfig audio{mic_bclk,mic_ws,mic_data,spk_bclk,spk_ws,spk_data,true,16,nullptr,nullptr,nullptr,true};
 sound=rio_esp_i2s_create(audio);
 if(sound){
  c.voice.bsp=rio_esp_i2s_callbacks(sound);
  c.shared_speaker_alert=true; // speaker only; no vibration output
  c.local_tracks=tracks;c.local_track_count=track_count;
 }
 if(ssid.length()&&origin.startsWith("https://")&&token.length()&&ca.length()){
  c.enable_gateway=true;c.gateway={ssid.c_str(),password.c_str(),origin.c_str(),ca.c_str(),token.c_str()};
  sntp_set_time_sync_notification_cb(ntp_synced);
  configTime(0,0,"pool.ntp.org");
  auto* transport=rio_voice_esp_create({origin.c_str(),ca.c_str(),token.c_str()});
  if(sound&&transport&&rio_voice_esp_allocate(true,&c.voice.audio,&c.voice.audio_capacity,&c.voice.work,&c.voice.work_capacity)){
   c.enable_voice=true;c.voice.transport_ctx=transport;c.voice.http=rio_voice_esp_http;c.voice.ready=rio_voice_esp_ready;
   c.voice.sha256=rio_voice_esp_sha256;c.voice.sample_rate=16000;c.voice.voice_id="stella";c.voice.boot_nonce=esp_random()|1;
   c.voice.bsp=rio_esp_i2s_callbacks(sound);
  }
 }else if(ssid.length()){
  WiFi.persistent(false);WiFi.mode(WIFI_STA);WiFi.setSleep(true);
  WiFi.begin(ssid.c_str(),password.c_str());
  sntp_set_time_sync_notification_cb(ntp_synced);
  configTime(0,0,"pool.ntp.org");
  Serial.println("RiOS: Wi-Fi enabled for NTP/RTC clock sync (gateway not configured)");
 }
 running=rio_rtos_start(c);if(running)ledcWrite(backlight,512);return running;
}
void rio_waveshare_poll(){
 poll_diagnostics();
 if(!running)return;RioRawInput raw{};raw.crown_down=digitalRead(boot)==LOW;
 // Sample at 25 Hz only when the shared bus is immediately available, so
 // shake wake never invents motion or monopolizes touch/RTC.
 static uint32_t last_motion=0;uint32_t now=millis();
 if(imu_available&&now-last_motion>=40){
  last_motion=now;BusLock lock(0);
  if(lock.held){
   raw.motion_sample=true;
   raw.motion_valid=read_accel_locked(raw.gx,raw.gy,raw.gz);
  }
 }
 if(power_wake.poll(digitalRead(power_key)==LOW,now))rio_rtos_board_emit(nullptr,{RioBoardEvent::Wake,0});
 rio_board_conditioner_poll(&keys,raw,now,rio_rtos_board_emit,nullptr);
}
