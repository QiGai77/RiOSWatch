#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstring>
#include <atomic>

namespace rio_ws146 {
constexpr int64_t rtc_min_utc=1704067200LL, rtc_max_utc=4102444799LL;
// Separate PWR input is wake-only. Never change the battery hold latch
// from a key event before the board's physical shutdown behavior is confirmed.
struct PowerKeyWake {
 bool initialized=false,raw=false,stable=false,armed=false;uint32_t changed=0;
 bool poll(bool down,uint32_t now){
  if(!initialized){initialized=true;raw=stable=down;changed=now;armed=!down;return false;}
  if(down!=raw){raw=down;changed=now;}
  if(raw==stable||now-changed<25)return false;
  stable=raw;if(!stable){armed=true;return false;}
  if(!armed)return false;armed=false;return true;
 }
};
// SNTP callback only posts a request. The sensor worker owns cadence and
// performs I2C/RTC writes; the callback never takes the I2C mutex.
class RtcSyncRequest {
 std::atomic<bool> pending{false};
 bool attempted=false;uint32_t last_attempt=0;
public:
 void request(){pending.store(true,std::memory_order_release);}
 bool begin(uint32_t now){
  if(attempted&&now-last_attempt<30000)return false;
  // Consume the current request before writing. A newer callback occurring
  // during the I2C/readback operation sets pending again and is not erased.
  if(!pending.exchange(false,std::memory_order_acq_rel))return false;
  attempted=true;last_attempt=now;return true;
 }
 void complete(bool success){if(!success)request();}
};
constexpr uint8_t rtc_utc_tag=0xa7; // PCF85063A dedicated RAM byte, written only after NTP/readback
inline bool leap(unsigned y){return y%4==0&&(y%100!=0||y%400==0);}
inline unsigned month_days(unsigned y,unsigned m){
 constexpr unsigned lens[]={31,28,31,30,31,30,31,31,30,31,30,31};
 return m>=1&&m<=12?lens[m-1]+unsigned(m==2&&leap(y)):0;
}
inline int bcd(uint8_t v){return (v&15)<=9&&(v>>4)<=9?int(v>>4)*10+(v&15):-1;}
inline uint8_t to_bcd(unsigned v){return uint8_t((v/10)*16+v%10);}
inline bool decode_rtc(uint8_t control,const uint8_t (&r)[7],int64_t& epoch){
 // STOP, 12h mode, oscillator-stop and reserved bits all fail closed.
 if((control&0xa2)||(r[0]&0x80)||(r[1]&0x80)||(r[2]&0xc0)||(r[3]&0xc0)||(r[4]&0xf8)||(r[5]&0xe0))return false;
 int ss=bcd(r[0]),mm=bcd(r[1]),hh=bcd(r[2]),dd=bcd(r[3]),mo=bcd(r[5]),yy=bcd(r[6]);
 if(ss<0||ss>59||mm<0||mm>59||hh<0||hh>23||dd<1||mo<1||mo>12||yy<24||yy>99||r[4]>6)return false;
 unsigned y=2000+yy;if(unsigned(dd)>month_days(y,mo))return false;
 int64_t days=0;for(unsigned i=1970;i<y;i++)days+=365+leap(i);
 for(unsigned i=1;i<unsigned(mo);i++)days+=month_days(y,i);days+=dd-1;
 if(unsigned((days+4)%7)!=r[4])return false;
 int64_t value=days*86400+hh*3600+mm*60+ss;
 if(value<rtc_min_utc||value>rtc_max_utc)return false;epoch=value;return true;
}
inline bool encode_rtc(int64_t epoch,uint8_t (&r)[7]){
 if(epoch<rtc_min_utc||epoch>rtc_max_utc)return false;
 int64_t days=epoch/86400,rem=days;unsigned y=1970,m=1;
 while(rem>=365+leap(y)){rem-=365+leap(y);++y;}
 while(rem>=month_days(y,m)){rem-=month_days(y,m);++m;}
 auto secs=unsigned(epoch%86400);
 r[0]=to_bcd(secs%60);r[1]=to_bcd(secs/60%60);r[2]=to_bcd(secs/3600);
 r[3]=to_bcd(unsigned(rem)+1);r[4]=uint8_t((days+4)%7);r[5]=to_bcd(m);r[6]=to_bcd(y-2000);
 return true;
}
inline bool rtc_trusted(uint8_t marker,uint8_t control,const uint8_t (&r)[7],int64_t& epoch){
 return marker==rtc_utc_tag&&decode_rtc(control,r,epoch);
}
inline bool supported_music_name(const char* name){
 if(!name)return false;size_t n=std::strlen(name);
 if(n<5||n>80||name[0]=='.')return false;
 for(size_t i=0;i<n;i++){unsigned char c=name[i];if(c<32||c==127||c=='/'||c=='\\'||c==':')return false;}
 const char* ext=name+n-4;
 return ext[0]=='.'&&(ext[1]=='w'||ext[1]=='W')&&(ext[2]=='a'||ext[2]=='A')&&(ext[3]=='v'||ext[3]=='V');
}
inline uint32_t wav_u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
inline bool supported_music_header(const uint8_t (&h)[44],uint64_t size){
 // Match rio_local_music.cpp: canonical mono 24 kHz 16-bit PCM, bounded data.
 if(std::memcmp(h,"RIFF",4)||std::memcmp(h+8,"WAVEfmt ",8)||wav_u32(h+16)!=16||
    wav_u32(h+20)!=0x10001||wav_u32(h+24)!=24000||wav_u32(h+28)!=48000||
    wav_u32(h+32)!=0x100002||std::memcmp(h+36,"data",4))return false;
 uint32_t n=wav_u32(h+40);
 return n&&n%2==0&&n<=128u*1024*1024&&wav_u32(h+4)==n+36&&size==uint64_t(n)+44;
}
}
