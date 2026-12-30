#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstdio>
#include <cstring>

namespace rio_ws146 {
// Only the exact, bounded command is accepted; never executes user text.
struct DiagnosticCommand {
 char line[24]{};unsigned used=0;bool overflow=false,cr=false;
 bool feed(char c){
  if(c=='\n'){
   bool match=!overflow&&used==13&&!memcmp(line,"rios-selftest",13);
   overflow=false;cr=false;used=0;return match;
  }
  // Accept CRLF only as the line terminator, not embedded CR bytes.
  if(cr){overflow=true;return false;}
  if(c=='\r'){cr=true;return false;}
  if(c<32||c>126||used>=sizeof line){overflow=true;return false;}
  if(!overflow)line[used++]=c;
  return false;
 }
};
constexpr size_t diagnostic_capacity = 960;
struct Diagnostics {
 uint32_t ui_overruns=0,dropped_inputs=0;
 uint32_t ui_stack=0,voice_stack=0,sensor_stack=0;
 uint32_t internal_free=0,internal_min=0,internal_largest=0,psram_free=0;
 uint32_t uptime_ms=0,display_flushes=0,display_errors=0,touch_reports=0,sensor_samples=0;
 bool runtime_ready=false,display_fault=false,imu_initialized=false,imu_checked=false,imu_valid=false;
 bool rtc_checked=false,rtc_valid=false,sd_mounted_at_boot=false,audio_configured=false,alert_configured=false;
 bool gateway_worker_started=false,voice_configured=false,boot_down=false,pwr_down=false;
 uint16_t battery_mv=0;
 uint64_t sd_bytes_at_boot=0;
 uint8_t wav_tracks=0;
};
inline const char* truth(bool b){return b?"true":"false";}
inline bool diagnostic_json(const Diagnostics& d,char* out,size_t cap){
 if(!out||!cap)return false;
 char volts[12]="null";if(d.battery_mv>=2500&&d.battery_mv<=4400)std::snprintf(volts,sizeof volts,"%u",unsigned(d.battery_mv));
 int n=std::snprintf(out,cap,
  "{\"schema\":1,\"board\":\"waveshare-esp32-s3-touch-lcd-1.46\",\"uptime_ms\":%lu,"
  "\"runtime_ready\":%s,\"display_flushes\":%lu,\"display_errors\":%lu,\"display_fault\":%s,"
  "\"touch_reports\":%lu,\"boot_down\":%s,\"pwr_down\":%s,\"imu_initialized\":%s,\"imu_checked\":%s,\"imu_valid\":%s,"
  "\"rtc_checked\":%s,\"rtc_valid\":%s,\"battery_mv\":%s,\"sensor_samples\":%lu,"
  "\"sd_mounted_at_boot\":%s,\"sd_bytes_at_boot\":%llu,\"wav_tracks\":%u,\"audio_configured\":%s,"
  "\"alert_configured\":%s,\"gateway_worker_started\":%s,\"voice_configured\":%s,"
  "\"perf\":{\"ui_overruns\":%lu,\"dropped_inputs\":%lu,"
  "\"ui_stack\":%lu,\"voice_stack\":%lu,\"sensor_stack\":%lu,"
  "\"internal_free\":%lu,\"internal_min\":%lu,\"internal_largest\":%lu,\"psram_free\":%lu}}",
  (unsigned long)d.uptime_ms,truth(d.runtime_ready),(unsigned long)d.display_flushes,(unsigned long)d.display_errors,truth(d.display_fault),
  (unsigned long)d.touch_reports,truth(d.boot_down),truth(d.pwr_down),truth(d.imu_initialized),truth(d.imu_checked),truth(d.imu_valid),
  truth(d.rtc_checked),truth(d.rtc_valid),volts,(unsigned long)d.sensor_samples,truth(d.sd_mounted_at_boot),
  (unsigned long long)d.sd_bytes_at_boot,unsigned(d.wav_tracks),truth(d.audio_configured),truth(d.alert_configured),
  truth(d.gateway_worker_started),truth(d.voice_configured),
  (unsigned long)d.ui_overruns,(unsigned long)d.dropped_inputs,
  (unsigned long)d.ui_stack,(unsigned long)d.voice_stack,(unsigned long)d.sensor_stack,
  (unsigned long)d.internal_free,(unsigned long)d.internal_min,
  (unsigned long)d.internal_largest,(unsigned long)d.psram_free);
 return n>=0&&size_t(n)<cap;
}
}
