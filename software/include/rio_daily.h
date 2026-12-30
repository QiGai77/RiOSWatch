#pragma once
/* MCU-portable daily utility/state contract. No generated readings or hardware guesses. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define RIO_DAILY_RECORD_BYTES 20u
#define RIO_LOCAL_SENSOR_MAX_AGE_MS 5000u
#ifdef __cplusplus
extern "C" {
#endif
enum { RIO_CALC_CLEAR=16, RIO_CALC_DOT=10, RIO_CALC_ADD=11, RIO_CALC_SUB=12, RIO_CALC_MUL=13, RIO_CALC_DIV=14, RIO_CALC_EQ=15 };
typedef struct {
 double lhs, rhs; char display[24]; uint8_t len,op; bool entering,failed;
} RioCalc;
typedef struct {
 uint8_t volume, muted, alarm_enabled, brightness, dnd;
 uint16_t alarm_minutes;
 int32_t last_alarm_day; /* -1=not recorded; civil days since 1970 */
 uint8_t appearance;
 uint8_t island_mask;
 uint8_t onboarding_done;
 uint8_t profile_configured,language,name_choice,persona,tone,voice;
} RioDailySettings;
/* Only set flags for measurements actually acquired from the board. No sensor
 * estimates, diagnosis or interpolation. Consumer clears stale flags. */
enum { RIO_SENSOR_BATTERY=1, RIO_SENSOR_CHARGING=2, RIO_SENSOR_ACCEL=4,
       RIO_SENSOR_NOISE=8, RIO_SENSOR_HEART=16, RIO_SENSOR_SPO2=32, RIO_SENSOR_STEPS=64, RIO_SENSOR_VOLTAGE=128 };
typedef struct {
 uint16_t valid;
 float battery_pct, accel_x_g, accel_y_g, accel_z_g, noise_dbfs, heart_bpm, spo2_pct;
 bool charging;
 uint32_t steps_today;
 uint16_t battery_mv; // ADC terminal voltage, not a charge percentage
} RioLocalSensors;
#ifdef __cplusplus
}
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace rio_daily {
// One saturation rule shared by the state machine and both LVGL skins.
inline constexpr uint64_t stopwatch_limit_ms = 359999990ULL;
inline constexpr bool stopwatch_limit_reached(uint32_t seconds, uint8_t centiseconds) {
    return uint64_t(seconds) * 1000 + uint64_t(centiseconds) * 10 >= stopwatch_limit_ms;
}
inline void calc_reset(RioCalc& c){c={};c.display[0]='0';c.display[1]=0;c.len=1;}
inline void calc_error(RioCalc& c){calc_reset(c);std::strcpy(c.display,"Error");c.len=5;c.failed=true;}
inline bool calc_format(RioCalc& c,double n){
 if(!std::isfinite(n)||std::fabs(n)>1e100){calc_error(c);return false;}
 if(n==0)n=0; // normalize negative zero
 int k=std::snprintf(c.display,sizeof c.display,"%.10g",n);
 if(k<=0||size_t(k)>=sizeof c.display){calc_error(c);return false;}c.len=uint8_t(k);return true;
}
inline bool calc_apply(RioCalc& c,double v){
 switch(c.op){case RIO_CALC_ADD:c.lhs+=v;break;case RIO_CALC_SUB:c.lhs-=v;break;
 case RIO_CALC_MUL:c.lhs*=v;break;case RIO_CALC_DIV:if(v==0){calc_error(c);return false;}c.lhs/=v;break;default:c.lhs=v;}
 c.rhs=v;return calc_format(c,c.lhs);
}
inline bool calc_press(RioCalc& c,unsigned key){
 if(key>RIO_CALC_CLEAR)return false;if(key==RIO_CALC_CLEAR){calc_reset(c);return true;}
 if(c.failed){if(key>RIO_CALC_DOT)return false;calc_reset(c);}
 if(key<=RIO_CALC_DOT){
   if(!c.entering){c.display[0]='0';c.display[1]=0;c.len=1;c.entering=true;}
   if(key==RIO_CALC_DOT){if(std::strchr(c.display,'.'))return false;if(c.len>=12)return false;c.display[c.len++]='.';c.display[c.len]=0;return true;}
   if(c.len==1&&c.display[0]=='0'){c.display[0]=char('0'+key);return true;}
   if(c.len>=12)return false;c.display[c.len++]=char('0'+key);c.display[c.len]=0;return true;
 }
 // Pocket calculator convention: evaluate left to right. Consecutive operators replace pending operation.
 if(c.entering){char* end=nullptr;double n=std::strtod(c.display,&end);if(!end||*end||!calc_apply(c,n))return true;c.entering=false;}
 if(key==RIO_CALC_EQ){c.op=0;return true;}
 c.op=uint8_t(key);return true;
}
inline bool prefs_valid(const RioDailySettings& s){
 return s.profile_configured<=1&&s.language<3&&s.name_choice<3&&s.persona<3&&s.tone<3&&s.voice<2&&s.onboarding_done<=1&&s.island_mask<=31&&s.appearance<12&&s.volume<=100&&s.muted<=1&&s.alarm_enabled<=1&&s.brightness>=25&&s.brightness<=100&&s.dnd<=1&&s.alarm_minutes<1440&&s.last_alarm_day>=-1&&s.last_alarm_day<=47482;
}
inline bool prefs_equal(const RioDailySettings& a,const RioDailySettings& b){
 return a.profile_configured==b.profile_configured&&a.language==b.language&&a.name_choice==b.name_choice&&a.persona==b.persona&&a.tone==b.tone&&a.voice==b.voice&&a.onboarding_done==b.onboarding_done&&a.island_mask==b.island_mask&&a.appearance==b.appearance&&a.volume==b.volume&&a.muted==b.muted&&a.alarm_enabled==b.alarm_enabled&&a.brightness==b.brightness&&a.dnd==b.dnd&&a.alarm_minutes==b.alarm_minutes&&a.last_alarm_day==b.last_alarm_day;
}
inline uint32_t crc32(const uint8_t* b,size_t n){
 uint32_t v=0xffffffffu;while(n--){v^=*b++;for(int i=0;i<8;i++)v=(v>>1)^((v&1)?0xedb88320u:0);}return v^0xffffffffu;
}
inline void put32(uint8_t* b,uint32_t x){for(int i=0;i<4;i++)b[i]=uint8_t(x>>(8*i));}
inline uint32_t get32(const uint8_t* b){return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);}
inline bool prefs_encode(const RioDailySettings& s,uint8_t* b,size_t n){
 if(!b||n!=RIO_DAILY_RECORD_BYTES||!prefs_valid(s))return false;
 std::memset(b,0,n);b[0]='R';b[1]='I';b[2]='O';b[3]=s.profile_configured?'5':'4';b[11]=uint8_t(s.appearance|((s.island_mask&15)<<4));b[4]=uint8_t(s.volume|((s.island_mask&16)<<3));b[5]=uint8_t(s.muted|(s.onboarding_done<<1));b[6]=s.alarm_enabled;b[7]=s.brightness;b[8]=s.dnd;b[9]=uint8_t(s.alarm_minutes);b[10]=uint8_t(s.alarm_minutes>>8);if(s.profile_configured){b[5]|=uint8_t((s.language<<2)|(s.name_choice<<4)|(s.persona<<6));b[6]|=uint8_t((s.tone<<1)|(s.voice<<3));}
 put32(b+12,uint32_t(s.last_alarm_day+1));put32(b+16,crc32(b,16));return true;
}
inline bool prefs_decode(const uint8_t* b,size_t n,RioDailySettings& s){
 if(!b||n!=RIO_DAILY_RECORD_BYTES||(std::memcmp(b,"RIO5",4)&&std::memcmp(b,"RIO4",4)&&std::memcmp(b,"RIO3",4)&&(std::memcmp(b,"RIO2",4)||b[11]))||get32(b+16)!=crc32(b,16)||get32(b+12)>47483)return false;
 bool v5=!std::memcmp(b,"RIO5",4);bool v4=v5||!std::memcmp(b,"RIO4",4);RioDailySettings v{uint8_t(v4?b[4]&127:b[4]),uint8_t(v4?b[5]&1:b[5]),uint8_t(v5?b[6]&1:b[6]),b[7],b[8],uint16_t(b[9]|uint16_t(b[10])<<8),int32_t(get32(b+12))-1,uint8_t(v4?b[11]&15:b[11]),uint8_t(v4?((b[11]>>4)|((b[4]>>3)&16)):15),uint8_t(v4?((b[5]>>1)&1):1)};
 if(v5){if(b[6]&0xF0)return false;v.profile_configured=1;v.language=(b[5]>>2)&3;v.name_choice=(b[5]>>4)&3;v.persona=(b[5]>>6)&3;v.tone=(b[6]>>1)&3;v.voice=(b[6]>>3)&1;}if(!prefs_valid(v))return false;s=v;return true;
}
inline bool range(float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;}
inline RioLocalSensors sanitize(RioLocalSensors s){
 s.valid&=255;if(s.battery_mv<2500||s.battery_mv>4400)s.valid&=~RIO_SENSOR_VOLTAGE;if(!range(s.battery_pct,0,100))s.valid&=~RIO_SENSOR_BATTERY;
 if(!range(s.accel_x_g,-16,16)||!range(s.accel_y_g,-16,16)||!range(s.accel_z_g,-16,16))s.valid&=~RIO_SENSOR_ACCEL;
 if(!range(s.noise_dbfs,-160,0))s.valid&=~RIO_SENSOR_NOISE;
 if(!range(s.heart_bpm,20,250))s.valid&=~RIO_SENSOR_HEART;
 if(!range(s.spo2_pct,50,100))s.valid&=~RIO_SENSOR_SPO2;
 if(s.steps_today>1000000u)s.valid&=~RIO_SENSOR_STEPS;
 return s;
}
}
#endif
