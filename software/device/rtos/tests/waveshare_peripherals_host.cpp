#include "../../boards/waveshare_146/bsp/rio_waveshare_peripherals.h"
#include "../../boards/waveshare_146/bsp/rio_waveshare_diagnostics.h"
#include "../../boards/waveshare_146/bsp/rio_waveshare_touch.h"
#include <cassert>
#include <iostream>
using namespace rio_ws146;
int main(){
 // Hardware protocol fixture: truncated point payload cannot become a
 // trusted finger-up event. Explicit zero weight is the valid release.
 uint8_t points[65]{};points[4]=1;points[5]=0x44;points[6]=0x66;points[7]=0x11;points[8]=1;
 auto contact=decode_touch_report(1,points,10);
 assert(contact.report==TouchReport::Contact&&contact.x==324&&contact.y==358);
 for(size_t n=0;n<=65;n++)if(n<10||n>64||(n-4)%6)assert(decode_touch_report(1,points,n).report==TouchReport::Fault);
 points[8]=0;assert(decode_touch_report(1,points,10).report==TouchReport::Release);
 points[4]=11;assert(decode_touch_report(1,points,10).report==TouchReport::Fault);
 points[4]=1;points[10]=1;assert(decode_touch_report(1,points,16).report==TouchReport::Fault);
 points[10]=2;points[14]=1;assert(decode_touch_report(1,points,16).report==TouchReport::Contact);
 points[4]=0xf6;assert(decode_touch_report(2,points,6).report==TouchReport::Fault);
 assert(decode_touch_report(2,points,7).report==TouchReport::Gesture);
 assert(decode_touch_report(1,points,7).report==TouchReport::Fault);
 assert(decode_touch_report(0,points,7).report==TouchReport::Fault);
 std::cout<<"PASS SPD2010 point/report lengths, invalid IDs, explicit lift and non-click gesture\n";
 DiagnosticCommand cmd{};auto feed=[&](const char* input){bool got=false;while(*input)got|=cmd.feed(*input++);return got;};
 assert(!feed("rios-selftest"));assert(feed("\r\n"));assert(!feed("erase\n"));assert(!feed("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"));assert(feed("rios-selftest\n"));assert(!feed("rios-\rselftest\n"));assert(!feed("rios-selftest\r\r\n"));assert(feed("rios-selftest\r\n"));
 Diagnostics d{};char report[diagnostic_capacity]{};
 assert(diagnostic_json(d,report,sizeof report)&&strstr(report,"\"battery_mv\":null")&&strstr(report,"\"rtc_valid\":false"));
 d.battery_mv=3901;d.runtime_ready=true;d.display_flushes=345;d.sd_mounted_at_boot=true;d.sd_bytes_at_boot=128000000000ULL;
 assert(diagnostic_json(d,report,sizeof report)&&strstr(report,"\"battery_mv\":3901")&&strstr(report,"128000000000"));
 d.uptime_ms=d.display_flushes=d.display_errors=d.touch_reports=d.sensor_samples=UINT32_MAX;
 d.ui_overruns=d.dropped_inputs=d.ui_stack=d.voice_stack=d.sensor_stack=UINT32_MAX;
 d.internal_free=d.internal_min=d.internal_largest=d.psram_free=UINT32_MAX;
 d.sd_bytes_at_boot=UINT64_MAX;d.wav_tracks=32;
 assert(diagnostic_json(d,report,sizeof report));
 assert(strstr(report,"\"perf\":{\"ui_overruns\":4294967295"));
 assert(strstr(report,"\"psram_free\":4294967295}}"));
 static_assert(diagnostic_capacity+sizeof("RIO_SELFTEST \r\n")<=1024,"serial frame bound");
 char too_small[32];assert(!diagnostic_json(d,too_small,sizeof too_small));
 PowerKeyWake key{};
 assert(!key.poll(true,0));assert(!key.poll(true,100)); // held at startup
 assert(!key.poll(false,110));assert(!key.poll(false,135));
 assert(!key.poll(true,140));assert(!key.poll(false,150)); // bounce
 assert(!key.poll(true,160));assert(!key.poll(true,184));assert(key.poll(true,185));
 assert(!key.poll(true,500));assert(!key.poll(false,510));assert(!key.poll(false,535));
 assert(!key.poll(true,0xfffffff0u));assert(key.poll(true,9)); // wrap
 // A second SNTP correction may arrive while the first RTC write is in
 // progress. Its request must survive completion of that earlier write.
 RtcSyncRequest sync{};
 assert(!sync.begin(0));sync.request();assert(sync.begin(10));
 sync.request();sync.complete(true);
 assert(!sync.begin(30009));assert(sync.begin(30010));sync.complete(false);
 assert(!sync.begin(60009));assert(sync.begin(60010));sync.complete(true);
 assert(!sync.begin(90010)); // no unsolicited retry
 RtcSyncRequest wrapped{};wrapped.request();assert(wrapped.begin(0xfffffff0u));wrapped.complete(false);
 assert(!wrapped.begin(29983));assert(wrapped.begin(29984));wrapped.complete(true);
 assert(!wrapped.begin(59984));
 uint8_t r[7]{};int64_t t=0;
 for(int64_t day=rtc_min_utc;day<=rtc_max_utc;day+=86400){
  for(int64_t sec:{day,day+86399}){
   assert(encode_rtc(sec,r));assert(decode_rtc(0,r,t)&&t==sec);
   assert(rtc_trusted(rtc_utc_tag,0,r,t)&&t==sec);
  }
 }
 assert(!encode_rtc(rtc_min_utc-1,r)&&!encode_rtc(rtc_max_utc+1,r));
 assert(encode_rtc(1709251199,r)); // leap-day end
 assert(r[3]==0x29&&r[5]==0x02&&r[6]==0x24);
 assert(!rtc_trusted(0,0,r,t));assert(!decode_rtc(0x20,r,t));assert(!decode_rtc(2,r,t));
 r[0]|=0x80;assert(!decode_rtc(0,r,t));r[0]=0x5a;assert(!decode_rtc(0,r,t));
 assert(encode_rtc(1709251199,r));r[3]=0x30;assert(!decode_rtc(0,r,t));
 assert(encode_rtc(1709251199,r));r[4]=7;assert(!decode_rtc(0,r,t));
 assert(supported_music_name("track.WAV")&&supported_music_name("study.wav"));
 assert(!supported_music_name("../a.wav")&&!supported_music_name("a/b.wav")&&!supported_music_name("a.mp3")&&!supported_music_name(".a.wav")&&!supported_music_name(nullptr));
 uint8_t h[44]{};memcpy(h,"RIFF",4);memcpy(h+8,"WAVEfmt ",8);memcpy(h+36,"data",4);
 auto put=[&](unsigned i,uint32_t x){for(unsigned j=0;j<4;j++)h[i+j]=uint8_t(x>>(8*j));};
 put(4,40);put(16,16);put(20,0x10001);put(24,24000);put(28,48000);put(32,0x100002);put(40,4);
 assert(supported_music_header(h,48));assert(!supported_music_header(h,46));put(24,44100);assert(!supported_music_header(h,48));put(24,24000);put(40,3);assert(!supported_music_header(h,47));
 std::cout<<"Waveshare RTC calendar, invalid flags, UTC tag, overlapping SNTP sync/retry/wrap, WAV, diagnostics and PWR debounce passed\n";
}
