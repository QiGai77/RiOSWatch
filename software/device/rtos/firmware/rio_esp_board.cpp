#include "rio_esp_board.h"
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <driver/gpio.h>
#include <nvs.h>
#include <esp_log.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <new>
namespace {
// Reject S3 strap, native USB, SPI flash/OPI PSRAM signals and unsupported GPIO.
// An external PCB-specific collision audit remains required for all other pins.
bool pin_ok(int p,bool output=false){
 if(p<0||p>48||p==0||p==3||p==45||p==46||p==19||p==20||(p>=26&&p<=37))return false;
 return output?GPIO_IS_VALID_OUTPUT_GPIO(p):GPIO_IS_VALID_GPIO(p);
}
bool distinct(const int* p,size_t n){for(size_t i=0;i<n;i++)for(size_t j=i+1;j<n;j++)if(p[i]==p[j])return false;return true;}
bool level(int pin,bool low){return digitalRead(pin)==(low?LOW:HIGH);}
}
bool rio_esp_inputs_init(RioEspInputs* io,const RioEspInputPins& p,const RioBoardInputConfig& c){
 if(!io)return false;
 int pins[]={p.crown,p.plus,p.minus,p.encoder_a,p.encoder_b};
 for(int pin:pins)if(!pin_ok(pin))return false;
 if(!distinct(pins,5)||!rio_board_conditioner_init(&io->conditioner,c))return false;
 io->pins=p;for(int pin:pins)pinMode(pin,p.buttons_active_low?INPUT_PULLUP:INPUT_PULLDOWN);
 io->initialized=true;return true;
}
void rio_esp_inputs_poll(RioEspInputs* io,uint32_t now,const RioLocalSensors* motion){
 if(!io||!io->initialized)return;
 const auto& p=io->pins;bool low=p.buttons_active_low;RioRawInput r{};
 r.crown_down=level(p.crown,low);r.plus_down=level(p.plus,low);r.minus_down=level(p.minus,low);r.encoder_a=level(p.encoder_a,low);r.encoder_b=level(p.encoder_b,low);
 r.motion_sample=motion!=nullptr;
 if(motion&&(motion->valid&RIO_SENSOR_ACCEL)){auto m=rio_daily::sanitize(*motion);if(m.valid&RIO_SENSOR_ACCEL){r.motion_valid=true;r.gx=m.accel_x_g;r.gy=m.accel_y_g;r.gz=m.accel_z_g;}}
 rio_board_conditioner_poll(&io->conditioner,r,now,rio_rtos_board_emit,nullptr);
}
void rio_esp_inputs_end(RioEspInputs* io){if(io&&io->initialized){rio_board_conditioner_release(&io->conditioner,rio_rtos_board_emit,nullptr);io->initialized=false;}}
RioPrefsLoad rio_esp_prefs_load(void*,uint8_t* b,size_t n){
 if(!b||n!=RIO_DAILY_RECORD_BYTES)return RioPrefsLoad::Invalid;
 nvs_handle_t h;esp_err_t e=nvs_open("rios_watch",NVS_READONLY,&h);
 if(e==ESP_ERR_NVS_NOT_FOUND)return RioPrefsLoad::Missing;
 if(e!=ESP_OK)return RioPrefsLoad::IoError;
 size_t required=0;e=nvs_get_blob(h,"settings",nullptr,&required);
 if(e==ESP_ERR_NVS_NOT_FOUND){nvs_close(h);return RioPrefsLoad::Missing;}
 if(e!=ESP_OK){nvs_close(h);return RioPrefsLoad::IoError;}
 if(required!=n){nvs_close(h);return RioPrefsLoad::Invalid;}
 e=nvs_get_blob(h,"settings",b,&required);nvs_close(h);
 if(e!=ESP_OK)return RioPrefsLoad::IoError;
 RioDailySettings s{};return rio_daily::prefs_decode(b,required,s)?RioPrefsLoad::Read:RioPrefsLoad::Invalid;
}
bool rio_esp_prefs_save(void*,const uint8_t* b,size_t n){
 RioDailySettings s{};if(!rio_daily::prefs_decode(b,n,s))return false;
 nvs_handle_t h;if(nvs_open("rios_watch",NVS_READWRITE,&h)!=ESP_OK)return false;
 bool ok=nvs_set_blob(h,"settings",b,n)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);return ok;
}
bool rio_esp_clock_read(void* ctx,RioUtcSample* out){
 auto* c=(RioEspClockConfig*)ctx;if(!c||!out||!c->trusted_time||!c->trusted_time(c->ctx)||c->utc_offset_minutes < -720||c->utc_offset_minutes>840)return false;
 time_t t=time(nullptr);if(t<1704067200LL||t>4102444799LL)return false;
 *out={t,c->utc_offset_minutes};return true;
}
struct RioEspI2s {
 RioEspI2sConfig c{};
 i2s_chan_handle_t rx=nullptr,tx=nullptr;
 std::atomic<bool> amp_off_confirmed{false};
 std::atomic<uint8_t> volume{50};std::atomic<bool> muted{false};
};
namespace {
bool amp_set(RioEspI2s* a,bool on){
 a->amp_off_confirmed.store(false);
 if(a->c.fixed_amp_no_gpio)return true;
 if(a->c.amp_enable_checked){
  const bool ok=a->c.amp_enable_checked(a->c.amp_ctx,on);
  a->amp_off_confirmed.store(ok&&!on);
  if(!ok)ESP_LOGE("RIO_POWER","Amplifier control not confirmed; stop playback and verify hardware/reset");
  return ok;
 }
 // Legacy explicitly supplied board callback remains supported, but
 // its result cannot be advertised as confirmed.
 if(a->c.amp_enable){a->c.amp_enable(a->c.amp_ctx,on);return true;}
 return false;
}
void halt(i2s_chan_handle_t& ch){if(ch){i2s_channel_disable(ch);i2s_del_channel(ch);ch=nullptr;}}
bool mic_begin(void* ctx,uint32_t rate){
 auto* a=(RioEspI2s*)ctx;if(!a||a->rx||a->tx||(rate!=16000&&rate!=24000))return false;
 i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
 channel.dma_desc_num=4;channel.dma_frame_num=256;
 if(i2s_new_channel(&channel,nullptr,&a->rx)!=ESP_OK){a->rx=nullptr;return false;}
 i2s_std_config_t s{};
 s.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(rate);
 s.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,I2S_SLOT_MODE_MONO);
 s.slot_cfg.slot_mask=a->c.mic_right?I2S_STD_SLOT_RIGHT:I2S_STD_SLOT_LEFT;
 s.gpio_cfg.mclk=I2S_GPIO_UNUSED;s.gpio_cfg.bclk=(gpio_num_t)a->c.mic_bclk;s.gpio_cfg.ws=(gpio_num_t)a->c.mic_ws;
 s.gpio_cfg.dout=I2S_GPIO_UNUSED;s.gpio_cfg.din=(gpio_num_t)a->c.mic_data;
 if(i2s_channel_init_std_mode(a->rx,&s)!=ESP_OK||i2s_channel_enable(a->rx)!=ESP_OK){halt(a->rx);return false;}return true;
}
int mic_read(void* ctx,int16_t* out,size_t n){
 auto* a=(RioEspI2s*)ctx;if(!a||!a->rx||!out||!n||n>512)return -1;
 int32_t raw[512];size_t bytes=0;
 esp_err_t e=i2s_channel_read(a->rx,raw,n*sizeof(int32_t),&bytes,35);
 if((e!=ESP_OK&&e!=ESP_ERR_TIMEOUT)||bytes%sizeof(int32_t)||bytes>n*sizeof(int32_t))return -1;
 size_t count=bytes/sizeof(int32_t);
 for(size_t i=0;i<count;i++){int32_t sample=raw[i]/(int32_t(1u<<a->c.mic_shift));out[i]=(int16_t)std::clamp<int32_t>(sample,-32768,32767);}
 return int(count);
}
void mic_end(void* ctx){auto* a=(RioEspI2s*)ctx;if(a)halt(a->rx);}
bool speaker_begin(void* ctx,uint32_t rate,size_t n){
 auto* a=(RioEspI2s*)ctx;if(!a||a->tx||a->rx||rate!=24000||!n)return false;
 if(!amp_set(a,false))return false;
 i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1,I2S_ROLE_MASTER);
 channel.dma_desc_num=4;channel.dma_frame_num=256;
 if(i2s_new_channel(&channel,&a->tx,nullptr)!=ESP_OK){a->tx=nullptr;return false;}
 i2s_std_config_t s{};
 s.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(rate);
 s.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
 s.gpio_cfg.mclk=I2S_GPIO_UNUSED;s.gpio_cfg.bclk=(gpio_num_t)a->c.spk_bclk;s.gpio_cfg.ws=(gpio_num_t)a->c.spk_ws;
 s.gpio_cfg.dout=(gpio_num_t)a->c.spk_data;s.gpio_cfg.din=I2S_GPIO_UNUSED;
 if(i2s_channel_init_std_mode(a->tx,&s)!=ESP_OK||i2s_channel_enable(a->tx)!=ESP_OK){halt(a->tx);return false;}
 if(!amp_set(a,true)){amp_set(a,false);halt(a->tx);return false;}
 // MAX98357A typical turn-on is 7.5 ms; provide settling time.
 delay(12);
 return true;
}
bool speaker_write(void* ctx,const int16_t* in,size_t n){
 auto* a=(RioEspI2s*)ctx;if(!a||!a->tx||!in||!n||n>512)return false;
 int16_t stereo[1024];unsigned gain=a->muted.load()?0:a->volume.load();
 for(size_t i=0;i<n;i++){int16_t sample=(int16_t)(int32_t(in[i])*int(gain)/100);stereo[2*i]=stereo[2*i+1]=sample;}
 size_t done=0;return i2s_channel_write(a->tx,stereo,n*4,&done,80)==ESP_OK&&done==n*4;
}
void speaker_end(void* ctx,bool stopped){
 auto* a=(RioEspI2s*)ctx;if(a){
  // Allow a final bounded DMA descriptor drain via silence; stop cancels immediately.
  if(!stopped&&a->tx){int16_t zero[512]{};size_t done=0;for(int i=0;i<4;i++){if(i2s_channel_write(a->tx,zero,sizeof zero,&done,80)!=ESP_OK||done!=sizeof zero)break;}}
  amp_set(a,false);
  halt(a->tx);
 }
}
uint32_t ms(void*){return millis();}
}
RioEspI2s* rio_esp_i2s_create(const RioEspI2sConfig& c){
 int pins[]={c.mic_bclk,c.mic_ws,c.mic_data,c.spk_bclk,c.spk_ws,c.spk_data};
 for(int i=0;i<6;i++)if(!pin_ok(pins[i],i!=2))return nullptr;
 if(!distinct(pins,6)||c.mic_shift<8||c.mic_shift>24)return nullptr;
 auto* a=new(std::nothrow) RioEspI2s;if(a)a->c=c;return a;
}
void rio_esp_i2s_destroy(RioEspI2s* a){if(a){mic_end(a);speaker_end(a,true);delete a;}}
bool rio_esp_i2s_amp_off_confirmed(RioEspI2s* a){return a&&a->amp_off_confirmed.load();}
void rio_esp_i2s_volume(uint8_t level,bool mute,void* ctx){auto* a=(RioEspI2s*)ctx;if(a){a->volume.store(std::min<unsigned>(100,level));a->muted.store(mute);}}
RioVoiceBsp rio_esp_i2s_callbacks(RioEspI2s* a){
 RioVoiceBsp b{};if(!a)return b;b.ctx=a;b.capture_begin=mic_begin;b.capture_read=mic_read;b.capture_end=mic_end;
 b.playback_begin=speaker_begin;b.playback_write=speaker_write;b.playback_end=speaker_end;b.now_ms=ms;return b;
}
