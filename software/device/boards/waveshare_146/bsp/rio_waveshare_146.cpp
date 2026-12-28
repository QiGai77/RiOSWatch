#include "rio_waveshare_146.h"
#include "rio_waveshare_scale.h"
#include "rio_rtos_runtime.h"
#include "rio_esp_board.h"
#include "rio_voice_esp.h"
#include "rio_esp_fitness_store.h"
#include <Arduino.h>
#include <Wire.h>
#include <Preferences.h>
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
RioEspI2s* sound=nullptr;
RioEspClockConfig clock_cfg{480,[](void*){return time(nullptr)>=1704067200;},nullptr};
String ssid,password,origin,token,ca;
bool running=false;bool pen_down=false;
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
 BusLock(){held=i2c_mutex&&xSemaphoreTake(i2c_mutex,pdMS_TO_TICKS(50))==pdTRUE;}
 ~BusLock(){if(held)xSemaphoreGive(i2c_mutex);}
};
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
bool flush(int32_t x1,int32_t y1,int32_t x2,int32_t y2,const uint8_t* p,uint32_t stride,void*){
 int l=edge(x1),r=edge(x2+1),t=edge(y1),b=edge(y2+1);
 if(l==r||t==b)return true;
 if(!raster(x1,y1,x2,y2,p,stride,dma,dma_bytes))return false;
 if(esp_lcd_panel_draw_bitmap(panel,l,t,r,b,dma)!=ESP_OK)return false;
 // Never return the DMA buffer before the controller has released it.
 return xSemaphoreTake(completed,portMAX_DELAY)==pdTRUE;
}
bool touch_read(uint16_t reg,uint8_t* p,size_t n){
 uint8_t a[]={uint8_t(reg>>8),uint8_t(reg)};bool ok=i2c_read(touch,a,2,p,n);delayMicroseconds(200);return ok;
}
bool command(uint8_t reg,uint8_t arg){
 uint8_t tx[]={reg,0,arg,0};bool ok=i2c_write(touch,tx,4);delayMicroseconds(200);return ok;
}
bool pointer(int32_t* x,int32_t* y,bool* pressed,void*){
 BusLock lock;if(!lock.held)return false;
 uint8_t st[4]{};if(!touch_read(0x2000,st,4))return false;
 const unsigned len=unsigned(st[2])|(unsigned(st[3])<<8);
 if(st[1]&0x40){command(2,1);command(4,1);return false;}
 if(st[1]&0x20){command(0x50,0);command(0x46,0);command(2,1);return false;}
 if((st[1]&8)&&!len){if(!command(2,1))return false;*pressed=pen_down;return true;}
 if(!(st[0]&3)){if((st[0]&8)&&!command(2,1))return false;*pressed=pen_down;return true;}
 if(len<4||len>64)return false;
 uint8_t data[64]{};if(!touch_read(0x0003,data,len))return false;
 bool contact=false;int px=0,py=0;
 if((st[0]&1)&&len>=10&&(len-4)%6==0){
  for(unsigned i=4;i+5<len;i+=6)if(data[i]<=10&&data[i+4]){
   px=data[i+1]|((data[i+3]&0xf0)<<4);py=data[i+2]|((data[i+3]&15)<<8);contact=true;break;
  }
 }
 // A bounded drain of follow-up reports; errors cancel touch, never approve a click.
 bool done=false;
 for(unsigned k=0;k<5;++k){
  uint8_t h[8]{};if(!touch_read(0xfc02,h,8))return false;
  if(h[5]==0x82){done=command(2,1);break;}
  unsigned n=unsigned(h[2])|(unsigned(h[3])<<8);
  if(h[5]!=0||!n||n>sizeof data||!touch_read(0x0003,data,n))return false;
 }
 if(!done)return false;
 if(contact&&(px>=physical||py>=physical))return false;
 pen_down=contact;*pressed=contact;if(contact){*x=touch_coord(px);*y=touch_coord(py);}return true;
}
bool panel_output(void*,bool awake,uint8_t brightness){
 return ledcWrite(backlight,awake?unsigned(brightness)*1023/100:0);
}
void volume(uint8_t v,bool m,void*){if(sound)rio_esp_i2s_volume(v,m,sound);}
bool read_sensor(void*,RioSensorSample* s){
 *s={}; // Sensor polling is not a user wake event.
 // Vendor divider 3x / calibration. Voltage only, no invented SoC percent.
 unsigned mv=unsigned(uint64_t(analogReadMilliVolts(battery_adc))*300000u/99048u);
 if(mv>=2500&&mv<=4400){s->battery_mv=uint16_t(mv);s->local.battery_mv=uint16_t(mv);s->local.valid|=RIO_SENSOR_VOLTAGE;}
 if(imu_available){
  BusLock lock;if(lock.held){
   uint8_t reg=0x35,b[6]{};
   if(i2c_read(imu,&reg,1,b,sizeof b)){
    auto g=[&](int i){return float(int16_t(uint16_t(b[i])|(uint16_t(b[i+1])<<8)))/8192.0f;};
    s->local.accel_x_g=g(0);s->local.accel_y_g=g(2);s->local.accel_z_g=g(4);
    s->local.valid|=RIO_SENSOR_ACCEL;
   }
  }
 }
 return true;
}
}
bool rio_waveshare_start(){
 static_assert(RIO_W==rio_ws146::logical&&RIO_H==rio_ws146::logical);
 // Vendor power latch only while its physical power key is held at startup.
 pinMode(power_key,INPUT);pinMode(power_hold,OUTPUT);digitalWrite(power_hold,digitalRead(power_key)==LOW?HIGH:LOW);
 pinMode(boot,INPUT_PULLUP);pinMode(touch_int,INPUT_PULLUP);
 analogReadResolution(12);
 if(!Wire.begin(i2c_sda,i2c_scl,100000))return false;Wire.setTimeOut(40);
 i2c_mutex=xSemaphoreCreateMutex();if(!i2c_mutex)return false;
 if(!reset_devices()||!init_display())return false;
 imu_available=init_imu();
 RioBoardInputConfig input{};input.shake_wake=false;input.raise_wake=false;
 if(!rio_board_conditioner_init(&keys,input))return false;
 RioRtosConfig c{};c.device.draw_a=draw_a;c.device.draw_b=draw_b;c.device.draw_bytes_each=sizeof draw_a;
 c.device.flush=flush;c.device.touch=pointer;c.device.volume=volume;c.device.demo=false;c.device.profile=RIO_PROFILE_WAVESHARE_146;
 c.read_sensor=read_sensor;c.read_clock=rio_esp_clock_read;c.board_ctx=&clock_cfg;
 c.load_settings=rio_esp_prefs_load;c.save_settings=rio_esp_prefs_save;c.panel_output=panel_output;
 c.load_fitness=rio_esp_fitness_load;c.save_fitness=rio_esp_fitness_save;
 if(validate_assets()){c.svg_asset_read=asset_read;c.svg_asset_bytes=pack_bytes;}
 // Owner-provisioned NVS; no network or voice if any credential is missing.
 Preferences prefs;
 if(prefs.begin("rios_ws146",true,"rio_cfg")){
  ssid=prefs.getString("ssid");password=prefs.getString("wifi_pass");origin=prefs.getString("origin");
  token=prefs.getString("token");ca=prefs.getString("ca");prefs.end();
 }
 if(ssid.length()&&origin.startsWith("https://")&&token.length()&&ca.length()){
  c.enable_gateway=true;c.gateway={ssid.c_str(),password.c_str(),origin.c_str(),ca.c_str(),token.c_str()};
  configTime(0,0,"pool.ntp.org");
  // PCM5101 fixed board amplifier: software mute, never advertise a physical amp-off gate.
  RioEspI2sConfig audio{mic_bclk,mic_ws,mic_data,spk_bclk,spk_ws,spk_data,true,16,nullptr,nullptr,nullptr,true};
  sound=rio_esp_i2s_create(audio);
  auto* transport=rio_voice_esp_create({origin.c_str(),ca.c_str(),token.c_str()});
  if(sound&&transport&&rio_voice_esp_allocate(true,&c.voice.audio,&c.voice.audio_capacity,&c.voice.work,&c.voice.work_capacity)){
   c.enable_voice=true;c.voice.transport_ctx=transport;c.voice.http=rio_voice_esp_http;c.voice.ready=rio_voice_esp_ready;
   c.voice.sha256=rio_voice_esp_sha256;c.voice.sample_rate=16000;c.voice.voice_id="stella";c.voice.boot_nonce=esp_random()|1;
   c.voice.bsp=rio_esp_i2s_callbacks(sound);
  }
 }
 running=rio_rtos_start(c);if(running)ledcWrite(backlight,512);return running;
}
void rio_waveshare_poll(){
 if(!running)return;RioRawInput raw{};raw.crown_down=digitalRead(boot)==LOW;
 rio_board_conditioner_poll(&keys,raw,millis(),rio_rtos_board_emit,nullptr);
}
