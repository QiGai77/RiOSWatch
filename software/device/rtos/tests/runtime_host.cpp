#include "rio_rtos_runtime.h"
#include "freertos/task.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>
#include <vector>
#include <set>
#include <string>
#include <openssl/sha.h>
#include <unistd.h>
#include "rio_local_music.h"
std::thread::id owner;
std::atomic<unsigned> poll_count{0},voice_begin{0},voice_end{0},capture_reads{0},http_calls{0},talk_start{0},talk_end{0},minus_count{0},crown_count{0},sensor_count{0};
std::atomic<bool> http_inflight{false},got_reply{false};
RioEspVoiceHook hook=nullptr;void* hookctx=nullptr;
uint32_t cid=0,next_id=0;
RioModel model{};
RioDailySettings settings{50,0,1,80,0,420,-1};
std::atomic<unsigned> storage_writes{0},clock_updates{0},alert_on{0},panel_updates{0};
std::atomic<bool> invalid_prefs{false},settings_read{false},tts_subtitle{false};
std::atomic<unsigned> tts_calls{0},play_calls{0},play_ends{0},play_stopped{0};
std::atomic<uint32_t> reconciled_elapsed{0};std::atomic<unsigned> reconcile_calls{0};
std::atomic<bool> clock_queue_race_mode{false},clock_race_poll_active{false},clock_race_poll_entered{false};
std::atomic<bool> cancel_play{false},playing_busy{false},fail_play{false},verified_audio_failure{false},lose_plan_reply{false},plan_unknown{false},drop_ready_after_asr{false},transport_unready{false},preflight_failure{false};
std::atomic<unsigned> attempted_plan_side_effect{0};
std::atomic<unsigned> terminal_turns{0};bool stress_mode=false,speaker_alert_mode=false,power_idle_mode=false,gateway_retry_mode=false,prefs_retry_mode=false,prefs_permanent_mode=false,fitness_retry_mode=false,fitness_permanent_mode=false;
std::atomic<unsigned> fitness_attempts{0},saved_health_count{0};
std::atomic<unsigned> prefs_attempts{0},saved_volume{0};
std::atomic<unsigned> gateway_starts{0};std::atomic<bool> requested_reconnect{false},fixture_gateway_running{false};
std::atomic<unsigned> panel_dim{0},panel_off{0},panel_off_zero{0},panel_active{0},touch_forwarded{0};
std::atomic<bool> offline_cue_fixture{false},offline_cue_dnd_fixture{false},online_notice_fixture{false};
std::atomic<bool> touch_pressed{false};RioDeviceTouch actual_touch=nullptr;void* actual_touch_ctx=nullptr;
std::atomic<unsigned> tone_chunks{0},music_begins{0};std::atomic<bool> music_playing{false};bool music_voice_mode=false;
std::set<std::string> tts_ids;
rio_fitness::Fitness fitness;std::atomic<int> gps_request{RIO_GPS_NONE};std::atomic<uint32_t> test_generation{1};std::atomic<unsigned> gps_start_count{0},gps_stop_count{0},gps_submit_count{0},fitness_saved{0};std::atomic<bool> fitness_status_error{false};
static void assert_ui(){assert(std::this_thread::get_id()==owner);}
extern "C" {
bool rio_device_init(const RioDeviceConfig* cfg){owner=std::this_thread::get_id();if(power_idle_mode){actual_touch=cfg->touch;actual_touch_ctx=cfg->driver_ctx;}model={};model.brightness=80;model.volume=50;fitness.init();return true;}
const RioModel* rio_app_model(){assert_ui();return &model;}
bool rio_app_take_reconnect_request(){assert_ui();return requested_reconnect.exchange(false);}
bool rio_app_take_notice_wake(){assert_ui();return online_notice_fixture.exchange(false)&&!offline_cue_dnd_fixture.load();}
RioDailySettings rio_app_get_daily_settings(){assert_ui();return settings;}
bool rio_app_set_daily_settings(RioDailySettings s){assert_ui();settings=s;model.brightness=s.brightness;model.volume=s.volume;model.muted=s.muted;model.onboarding_done=s.onboarding_done!=0;return true;}
void rio_app_set_daily_capabilities(bool,bool,bool,bool err){assert_ui();model.prefs_storage_error=err;}
void rio_app_set_local_sensors(const RioLocalSensors* s){assert_ui();assert(s->valid&RIO_SENSOR_BATTERY);assert(s->battery_pct==73);assert(!(s->valid&RIO_SENSOR_HEART));sensor_count++;}
bool rio_app_set_utc_time(int64_t utc,int16_t offset){assert_ui();assert(utc>=1704067200);model.civil_time_valid=true;model.utc_seconds=utc;model.utc_offset_minutes=offset;clock_updates++;return true;}
bool rio_device_reconcile_elapsed(uint32_t elapsed){assert_ui();reconciled_elapsed=elapsed;++reconcile_calls;return true;}
bool rio_device_poll(uint32_t){assert_ui();poll_count++;if(clock_queue_race_mode&&!clock_race_poll_entered.exchange(true)){clock_race_poll_active=true;std::this_thread::sleep_for(std::chrono::milliseconds(100));clock_race_poll_active=false;}if(power_idle_mode){model.offline_ringing=offline_cue_fixture.load();model.dnd=offline_cue_dnd_fixture.load();}if(power_idle_mode&&actual_touch){int32_t x=0,y=0;bool down=false;if(actual_touch(&x,&y,&down,actual_touch_ctx)&&down)touch_forwarded++;}return true;}
void rio_app_dispatch(RioAction a,uint32_t value,void*){assert_ui();assert(a==RIO_ACT_OPEN_ONBOARDING&&value==0);}
void rio_app_input_crown_click(){assert_ui();crown_count++;if(prefs_retry_mode||prefs_permanent_mode){settings.volume=75;model.volume=75;}if(fitness_retry_mode||fitness_permanent_mode){fitness.clock(true,1770000901,480);RioLocalSensors sample{};sample.valid=RIO_SENSOR_STEPS;sample.steps_today=456;fitness.observe(&sample);}}
void rio_app_input_crown_turn(int){assert_ui();crown_count++;}
void rio_app_input_plus(){assert_ui();settings.volume=65;model.volume=65;model.alarm_ringing=true;
 fitness.clock(true,1770000000,480);fitness.health_action(1);RioLocalSensors sensor{};sensor.valid=RIO_SENSOR_STEPS;sensor.steps_today=123;fitness.observe(&sensor);
}
void rio_app_input_minus(){assert_ui();minus_count++;if(speaker_alert_mode)model.alarm_ringing=false;if(cid){cid=0;if(hook)hook(RIO_ACT_STOP,1,77,0,false,hookctx);}}
void rio_app_input_talk(bool p){assert_ui();if(p){++talk_start;cid=++next_id;if(hook&&!hook(RIO_ACT_TALK_START,1,77,cid,false,hookctx))cid=0;}else{++talk_end;if(cid&&hook)hook(RIO_ACT_TALK_END,1,77,cid,false,hookctx);}}
uint32_t rio_app_conversation_id(){assert_ui();return cid;}
bool rio_app_conversation_feedback(uint32_t e,uint32_t id,RioState state,const char* status,const char* t,bool){if(state==RIO_IDLE&&status&&strstr(status,"audio output interrupted")&&t&&strstr(t,"reply-ready"))verified_audio_failure=true;if(state==RIO_IDLE&&status&&strstr(status,"Plan outcome unconfirmed")&&(!t||!*t))plan_unknown=true;if(state==RIO_IDLE&&status&&!strcmp(status,"Agent plan unavailable")&&(!t||!*t))preflight_failure=true;assert_ui();assert(e==1&&id==cid);if(t&&strstr(t,"reply-ready"))got_reply=true;if(t&&strlen(t)<184&&strstr(t,"字幕"))tts_subtitle=true;return true;}
bool rio_app_end_conversation_scoped(uint32_t e,uint32_t id){assert_ui();assert(e==1&&id==cid);cid=0;++terminal_turns;return true;}
void rio_app_set_battery(uint8_t){assert_ui();}
void rio_app_set_gps_sources(uint8_t mask){assert_ui();assert((mask&RIO_GPS_LOCAL)!=0);}
RioGpsSource rio_app_fitness_requested_gps(){assert_ui();return RioGpsSource(gps_request.load());}
uint32_t rio_app_fitness_requested_generation(){assert_ui();return gps_request==RIO_GPS_LOCAL?test_generation.load():0;}
bool rio_app_submit_gps_fix_scoped(RioGpsSource source,uint32_t generation,const RioGpsFix* fix){assert_ui();assert(source==RIO_GPS_LOCAL);if(generation!=test_generation.load()||gps_request!=RIO_GPS_LOCAL)return false;if(fix){assert(rio_fitness::valid_fix(*fix));gps_submit_count++;}return true;}
uint32_t rio_app_fitness_revision(){assert_ui();return fitness.revision();}
bool rio_app_fitness_encode(uint8_t* b,size_t n,uint32_t* rev){assert_ui();return fitness.encode(b,n,rev);}
bool rio_app_fitness_restore(const uint8_t* b,size_t n){assert_ui();return fitness.restore(b,n);}
void rio_app_fitness_storage_status(bool,bool err){assert_ui();fitness_status_error=err;}

}
// Actual C++ runtime tested with LVGL display stub; AOD render itself target-only.
bool rio_aod_update(bool,const char*,uint32_t,void(*)(void*),void*){assert_ui();return true;}
bool gps_start(void*){assert(std::this_thread::get_id()!=owner);gps_start_count++;return true;}
RioGpsPoll gps_read(void*,RioGpsFix* out){assert(std::this_thread::get_id()!=owner);*out={25000000,121000000,1770000000,80,0,8,false};return RioGpsPoll::Fix;}
void gps_stop(void*){assert(std::this_thread::get_id()!=owner);gps_stop_count++;}
RioPrefsLoad fitness_load(void*,uint8_t*,size_t){return invalid_prefs?RioPrefsLoad::Invalid:RioPrefsLoad::Missing;}
bool fitness_save(void*,const uint8_t* in,size_t n){assert(std::this_thread::get_id()!=owner);assert(!invalid_prefs&&rio_fitness::valid_record(in,n));
 if(fitness_retry_mode||fitness_permanent_mode){const unsigned attempt=++fitness_attempts;if(attempt<=2||fitness_permanent_mode)return false;saved_health_count=in[13];}
 fitness_saved++;return true;}
void rio_esp_gateway_bind_voice(RioEspVoiceHook h,void* x){assert_ui();hook=h;hookctx=x;}
bool rio_esp_gateway_start(const RioEspGatewayConfig&){assert_ui();const unsigned n=++gateway_starts;bool ok=!gateway_retry_mode||n>1;fixture_gateway_running=ok;return ok;}
void rio_esp_gateway_poll(){assert_ui();}
void rio_esp_gateway_stop(){assert_ui();fixture_gateway_running=false;}
bool rio_esp_gateway_worker_active(){return fixture_gateway_running.load();}
bool rio_esp_gateway_cancel_plan(uint32_t remote,const char* rid){assert_ui();assert(remote==77&&rid&&strstr(rid,"-plan"));return true;}
bool begin(void*,uint32_t rate){assert(std::this_thread::get_id()!=owner);assert(rate==16000);voice_begin++;return true;}
int capture(void*,int16_t* p,size_t n){assert(std::this_thread::get_id()!=owner);++capture_reads;for(size_t i=0;i<n;i++)p[i]=i%2?11:-11;return (int)n;}
void end(void*){assert(std::this_thread::get_id()!=owner);voice_end++;}
uint32_t now_ms(void*){return xTaskGetTickCount();}
bool ready(void*){return !transport_unready.load();}
bool hash(const uint8_t*p,size_t n,uint8_t out[32]){return SHA256(p,n,out)!=nullptr;}
bool play_begin(void*,uint32_t rate,size_t n){assert(std::this_thread::get_id()!=owner);if(music_voice_mode&&n==1200){assert(rate==24000);music_begins++;music_playing=true;return true;}
 assert(rate==24000&&n==(speaker_alert_mode?24000u:cancel_play?8192u:4u));play_calls++;playing_busy=true;return true;}
bool play_write(void*,const int16_t* p,size_t n){assert(std::this_thread::get_id()!=owner);if(music_playing){assert(n&&n<=512);for(size_t i=0;i<n;++i)assert(p[i]==0);return true;}if(speaker_alert_mode){assert(n==480);bool nonzero=false;for(size_t i=0;i<n;i++){assert(p[i]>=-3000&&p[i]<=3000);nonzero|=p[i]!=0;}if(nonzero)tone_chunks++;vTaskDelay(20);return true;}assert(n==(cancel_play?512:4)&&p[0]==10);if(cancel_play)vTaskDelay(25);return !fail_play.load();}
void play_end(void*,bool stop){assert(std::this_thread::get_id()!=owner);if(music_playing.exchange(false))return;playing_busy=false;if(!stop)play_ends++;else play_stopped++;}
bool http(void*,const RioVoiceHttpRequest* req,RioVoiceHttpResponse* r,RioVoiceCancelCheck cancelled,void* ctx){
 assert(std::this_thread::get_id()!=owner);assert(req->remote_epoch==77);http_calls++;
 http_inflight=true;
 for(int i=0;i<(stress_mode?1:12);i++){if(cancelled(ctx)){http_inflight=false;return false;}vTaskDelay(stress_mode?1:10);}
 http_inflight=false;
 if(!strcmp(req->path,"/v1/plan")&&lose_plan_reply){++attempted_plan_side_effect;return false;}
 if(!strcmp(req->path,"/v1/tts")){
  ++tts_calls;assert(strstr(req->request_id,"tts-")&&tts_ids.insert(req->request_id).second);
  std::vector<uint8_t> pcm(cancel_play?16384:8);for(size_t i=0;i<pcm.size();i+=2)pcm[i]=10;
  memcpy(r->data,pcm.data(),pcm.size());r->used=pcm.size();r->status=200;
  strcpy(r->content_type,"application/octet-stream");r->sample_rate=24000;r->channels=1;r->bits=16;
  uint8_t d[32];hash(pcm.data(),pcm.size(),d);for(int i=0;i<32;i++)snprintf(r->sha256+i*2,3,"%02x",d[i]);return true;
 }
 const char* ans=!strcmp(req->path,"/v1/asr")?"{\"ok\":true,\"text\":\"test speech\",\"duration_ms\":40}":"{\"ok\":true,\"text\":\"字幕测试，语音分段播放。这里是真实 UTF-8 文本，不应在码点中间拆开。第一句包含足够长的内容，保持文本完整。第二句继续独立播报，字幕与音频对应，测试可用。第三句必须有完整结果。reply-ready\",\"proposal\":null}";
 if(!strcmp(req->path,"/v1/asr")){assert(req->body_size>=46&&!memcmp(req->body,"RIFF",4));if(drop_ready_after_asr)transport_unready=true;}
 else if(stress_mode)ans="{\"ok\":true,\"text\":\"reply-ready\",\"proposal\":null}";
 auto n=strlen(ans);assert(n<=r->capacity);memcpy(r->data,ans,n);r->used=n;r->status=200;strcpy(r->content_type,"application/json");return true;
}
bool sensor(void*,RioSensorSample* s){assert(std::this_thread::get_id()!=owner);*s={true,73,false,{}};return true;}
bool clock_read(void*,RioUtcSample* s){assert(std::this_thread::get_id()!=owner);if(clock_queue_race_mode){while(!clock_race_poll_active.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));std::this_thread::sleep_for(std::chrono::milliseconds(20));}*s={1770000000,480};return true;}
RioPrefsLoad load_settings(void*,uint8_t* out,size_t n){settings_read=true;RioDailySettings b{30,0,1,60,0,355,-1};assert(rio_daily::prefs_encode(b,out,n));if(invalid_prefs)out[4]^=0x01;return RioPrefsLoad::Read;}
bool save_settings(void*,const uint8_t* in,size_t n){assert(std::this_thread::get_id()!=owner);assert(!invalid_prefs);RioDailySettings d{};assert(rio_daily::prefs_decode(in,n,d));
 if(prefs_retry_mode||prefs_permanent_mode){assert(d.volume==65||d.volume==75);const unsigned attempt=++prefs_attempts;if(attempt<=2||prefs_permanent_mode)return false;saved_volume=d.volume;}
 else assert(d.volume==65);storage_writes++;return true;}
bool panel(void*,bool awake,uint8_t b){assert_ui();
 if(power_idle_mode){if(!awake){if(b==0)panel_off_zero++;panel_off++;}else if(b==25)panel_dim++;else{assert(b>=25&&b<=100);panel_active++;}}
 else assert(b>=25&&b<=100);
 panel_updates++;return true;
}
bool touch_fixture(int32_t* x,int32_t* y,bool* down,void*){assert_ui();*x=200;*y=200;*down=touch_pressed.load();return true;}
bool alert(void*,bool a,bool v){assert_ui();assert(!a||v);if(v)alert_on++;return true;}
template<class F>void until_impl(F f,const char* name,int ms=2000){for(int i=0;i<ms/5;i++){if(f())return;vTaskDelay(5);}fprintf(stderr,"Timeout %s polls=%u begun=%u ended=%u http=%u reply=%d minus=%u\n",name,poll_count.load(),voice_begin.load(),voice_end.load(),http_calls.load(),got_reply.load(),minus_count.load());assert(f());}
#define until(x) until_impl(x,#x)
int main(int argc,char** argv){
 const bool long_gap_mode=argc>1&&!strcmp(argv[1],"long_gap");
 clock_queue_race_mode=argc>1&&!strcmp(argv[1],"clock_queue_race");
 stress_mode=argc>1&&!strcmp(argv[1],"ptt_stress");speaker_alert_mode=argc>1&&!strcmp(argv[1],"speaker_alert");power_idle_mode=argc>1&&!strcmp(argv[1],"power_idle");gateway_retry_mode=argc>1&&!strcmp(argv[1],"gateway_start_retry");prefs_retry_mode=argc>1&&!strcmp(argv[1],"prefs_retry");prefs_permanent_mode=argc>1&&!strcmp(argv[1],"prefs_permanent_failure");fitness_retry_mode=argc>1&&!strcmp(argv[1],"fitness_retry");fitness_permanent_mode=argc>1&&!strcmp(argv[1],"fitness_permanent_failure");music_voice_mode=argc>1&&!strcmp(argv[1],"music_voice_block");invalid_prefs=argc>1&&!music_voice_mode&&!long_gap_mode&&!clock_queue_race_mode&&!stress_mode&&!speaker_alert_mode&&!power_idle_mode&&!gateway_retry_mode&&!prefs_retry_mode&&!prefs_permanent_mode&&!fitness_retry_mode&&!fitness_permanent_mode;
 std::vector<uint8_t> audio(RIO_VOICE_PLAYBACK_MAX),work(RIO_VOICE_WORK_BYTES);
 RioRtosConfig cfg{};cfg.enable_gateway=true;cfg.enable_voice=true;cfg.read_sensor=sensor;cfg.read_clock=clock_read;cfg.load_settings=load_settings;cfg.save_settings=save_settings;cfg.panel_output=panel;cfg.alert_output=alert;cfg.gps_sources=RIO_GPS_LOCAL;cfg.gps_start=gps_start;cfg.gps_poll=gps_read;cfg.gps_stop=gps_stop;cfg.load_fitness=fitness_load;cfg.save_fitness=fitness_save;
 cfg.voice.http=http;cfg.voice.ready=ready;cfg.voice.sha256=hash;
 cfg.voice.audio=audio.data();cfg.voice.audio_capacity=audio.size();cfg.voice.work=work.data();cfg.voice.work_capacity=work.size();
 cfg.voice.boot_nonce=13;cfg.voice.voice_id="stella";cfg.voice.sample_rate=16000;cfg.voice.bsp.capture_begin=begin;cfg.voice.bsp.capture_read=capture;cfg.voice.bsp.capture_end=end;cfg.voice.bsp.now_ms=now_ms;cfg.voice.bsp.playback_begin=play_begin;cfg.voice.bsp.playback_write=play_write;cfg.voice.bsp.playback_end=play_end;
 if(long_gap_mode||clock_queue_race_mode){cfg.enable_gateway=false;cfg.enable_voice=false;}
 if(power_idle_mode){cfg.enable_gateway=false;cfg.enable_voice=false;cfg.enable_power_policy=true;cfg.power={1000,1500,1500,25,8,false};cfg.device.touch=touch_fixture;}
 if(speaker_alert_mode){cfg.enable_gateway=false;cfg.enable_voice=false;cfg.alert_output=nullptr;cfg.shared_speaker_alert=true;}
 char music_path[]="/tmp/rios-music-fixture-XXXXXX";RioLocalTrack local_track{};
 if(music_voice_mode){
  auto fd=mkstemp(music_path);assert(fd>=0);auto* f=fdopen(fd,"wb");assert(f);
  uint8_t wav[44+2400]{};memcpy(wav,"RIFF",4);memcpy(wav+8,"WAVEfmt ",8);memcpy(wav+36,"data",4);
  auto put=[&](int at,uint32_t val){for(int i=0;i<4;++i)wav[at+i]=uint8_t(val>>(8*i));};
  put(4,2436);put(16,16);put(20,0x10001);put(24,24000);put(28,48000);put(32,0x100002);put(40,2400);
  assert(fwrite(wav,1,sizeof wav,f)==sizeof wav&&!fclose(f));local_track={music_path,"Fixture","",nullptr,nullptr,0};
  cfg.local_tracks=&local_track;cfg.local_track_count=1;
 }
 assert(rio_rtos_start(cfg));assert(!rio_rtos_start(cfg));
 if(music_voice_mode){
  until([]{return rio_rtos_stats().initialized&&rio_rtos_stats().voice_available&&rio_local_view().state==RioPlayState::Ready;});
  assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return capture_reads>0;});
  assert(rio_rtos_post({RioInputKind::Ptt,0}));until([]{return http_inflight.load();});
  // Actual shared worker is now blocked inside the voice HTTP fixture.
  // Owner taps Play during this interval; it must not become a deferred
  // speaker start after all ASR/plan/TTS operations finish.
  rio_local_command(1);until([]{return terminal_turns>=1&&play_ends>=2;});
  vTaskDelay(120);assert(music_begins==0&&rio_local_view().state==RioPlayState::Ready);
  rio_local_command(1);until([]{return music_begins==1&&rio_local_view().state==RioPlayState::Ended;});
  rio_rtos_shutdown();shim_join();unlink(music_path);assert(rio_rtos_stats().drained);
  puts("PASS actual RTOS voice worker HTTP blocked: Play rejected, explicit post-voice PCM starts once");return 0;
 }
 if(long_gap_mode){
  until([]{return rio_rtos_stats().initialized&&poll_count.load()>3;});
  shim_tick_offset.fetch_add(61000); // deterministic monotonic scheduling gap, no real 61s sleep
  until_impl([]{return reconcile_calls==1&&reconciled_elapsed>=61000;},"long elapsed reconciliation",1500);
  vTaskDelay(100);assert(reconcile_calls==1&&poll_count.load()>3);
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);puts("PASS long monotonic gap reaches bounded device reconciliation once");return 0;
 }
 if(clock_queue_race_mode){
  until([]{return clock_updates.load()>0&&clock_race_poll_entered.load();});
  assert(model.utc_seconds>=1770000000LL&&model.utc_seconds<1770000060LL);
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS clock sample published during UI poll uses a fresh monotonic tick");return 0;
 }
 if(fitness_retry_mode||fitness_permanent_mode){
  until([]{return rio_rtos_stats().initialized&&rio_rtos_stats().fitness_storage_available;});
  assert(rio_rtos_post({RioInputKind::Plus,0}));
  until([]{return fitness_attempts==1&&fitness_status_error.load();});
  // A new health row recorded while the prior save failed must be retained
  // in the retried complete CRC-valid record, without unbounded NVS writes.
  assert(rio_rtos_post({RioInputKind::CrownClick,0}));
  until_impl([]{return fitness_attempts==3;},"bounded fitness save retries",4500);
  if(fitness_retry_mode){
   until([]{return fitness_saved==1&&!fitness_status_error.load();});
   assert(saved_health_count==2&&rio_rtos_stats().fitness_storage_available);
  }else{
   until([]{return !rio_rtos_stats().fitness_storage_available&&fitness_status_error.load();});
   vTaskDelay(1300);assert(fitness_attempts==3&&fitness_saved==0);
  }
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS bounded fitness persistence retry, newest CRC-valid record wins, permanent failure stops writes");return 0;
 }
 if(prefs_retry_mode||prefs_permanent_mode){
  until([]{return rio_rtos_stats().initialized&&rio_rtos_stats().prefs_storage_available;});
  assert(rio_rtos_post({RioInputKind::Plus,0}));
  until([]{return prefs_attempts==1&&rio_rtos_stats().prefs_storage_error;});
  // The original implementation disables storage forever on a single false
  // return. A concurrent user setting change must supersede the failed value.
  assert(rio_rtos_post({RioInputKind::CrownClick,0}));
  until_impl([]{return prefs_attempts==3;},"bounded settings save retries",4500);
  if(prefs_retry_mode){
   until([]{return storage_writes==1&&!rio_rtos_stats().prefs_storage_error;});
   assert(saved_volume==75&&rio_rtos_stats().prefs_storage_available);
  }else{
   until([]{return !rio_rtos_stats().prefs_storage_available&&rio_rtos_stats().prefs_storage_error;});
   vTaskDelay(1300);assert(prefs_attempts==3&&storage_writes==0);
  }
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS bounded settings persistence retry, newest value wins, permanent failure stops writes");return 0;
 }
 if(gateway_retry_mode){
  until([]{return rio_rtos_stats().initialized&&gateway_starts.load()==1;});
  assert(!rio_rtos_stats().gateway_started);
  vTaskDelay(100);assert(gateway_starts.load()==1); // no fixed retry spin
  requested_reconnect=true;
  until([]{return gateway_starts.load()==2&&rio_rtos_stats().gateway_started;});
  // A terminal protocol/worker exit must clear the stale capability flag.
  fixture_gateway_running=false;
  until([]{return !rio_rtos_stats().gateway_started;});
  requested_reconnect=true;
  until([]{return gateway_starts.load()==3&&rio_rtos_stats().gateway_started;});
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS manual reconnect after synchronous gateway startup failure");return 0;
 }
 if(speaker_alert_mode){
  until([]{return rio_rtos_stats().initialized&&rio_rtos_stats().alert_available;});
  assert(rio_rtos_post({RioInputKind::Plus,0}));
  until([]{return tone_chunks>=3;});
  assert(rio_rtos_post({RioInputKind::Minus,0}));
  until([]{return play_stopped==1&&!playing_busy.load();});
  auto n=tone_chunks.load();vTaskDelay(100);assert(tone_chunks==n&&!playing_busy.load());
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS offline speaker alarm starts/stops on worker, bounded samples, no gateway/voice");return 0;
 }
 if(power_idle_mode){
  until([]{return rio_rtos_stats().initialized&&panel_active.load()>0;});
  until_impl([]{return panel_dim.load()>0&&panel_off_zero.load()>0;},"idle dim & off",3200);
  auto active=panel_active.load();auto ticks=rio_rtos_stats().ui_ticks;vTaskDelay(240);
  assert(rio_rtos_stats().ui_ticks-ticks<=7); // 60ms cadence instead of active 10ms
  // Real runtime receives a generic offline reminder while LCD is already off.
  // Wake once so it can be seen, with no alarm sound or perpetual active state.
  offline_cue_fixture=true;
  until([]{return panel_active.load()>1;});
  assert(alert_on==0);const auto wake_count=panel_active.load(),off_count=panel_off_zero.load();
  until_impl([&]{return panel_off_zero.load()>off_count;},"generic cue must allow subsequent idle off",3200);
  vTaskDelay(200);assert(panel_active.load()==wake_count&&alert_on==0);
  offline_cue_fixture=false;vTaskDelay(100);
  offline_cue_dnd_fixture=true;offline_cue_fixture=true;vTaskDelay(180);
  assert(panel_active.load()==wake_count&&alert_on==0);
  offline_cue_fixture=false;offline_cue_dnd_fixture=false;vTaskDelay(100);
  // A fresh online notice uses the same one-shot display wake policy;
  // no sound, no repeated wake when the notice is still unread.
  active=panel_active.load();auto off_before=panel_off_zero.load();online_notice_fixture=true;
  until_impl([&]{return panel_active.load()>active;},"online notice wake",1500);
  auto online_wake_count=panel_active.load();until_impl([&]{return panel_off_zero.load()>off_before;},"online notice subsequent idle off",3200);
  vTaskDelay(180);assert(panel_active.load()==online_wake_count&&alert_on==0);
  offline_cue_dnd_fixture=true;online_notice_fixture=true;vTaskDelay(180);assert(panel_active.load()==online_wake_count&&alert_on==0);
  offline_cue_dnd_fixture=false;vTaskDelay(100);
  active=panel_active.load();
  touch_pressed=true;
  until([&]{return panel_active.load()>active;});
  assert(panel_active.load()>active&&touch_forwarded.load()==0); // wake only
  vTaskDelay(100);assert(touch_forwarded.load()==0); // held wake touch remains suppressed
  touch_pressed=false;vTaskDelay(150);
  touch_pressed=true;until([]{return touch_forwarded.load()>0;});touch_pressed=false;
  rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
  puts("PASS idle dim/off, reduced UI cadence, silent generic cue wake/DND, wake-only touch and next gesture dispatch");return 0;
 }
 until([]{return rio_rtos_stats().initialized&&rio_rtos_stats().gateway_started;});
 assert(settings_read);assert(rio_rtos_stats().prefs_storage_error==invalid_prefs);
 if(stress_mode){
   // Start each turn immediately after the previous playback callback.
   // The prior worker may still be wiping its buffers and the final
   // UI event may be pending; the next PTT must not be lost.
   for(unsigned i=1;i<=100;++i){
     const auto reads_before=capture_reads.load();
     assert(rio_rtos_post({RioInputKind::Ptt,1}));
     // A host scheduling delay can exceed 20 ms before the first PCM read.
     // Wait for a real captured block, not a guessed wall-clock delay.
     until([&]{return voice_begin>=i&&capture_reads>reads_before;});
     assert(rio_rtos_post({RioInputKind::Ptt,0}));
     until([&]{return play_ends>=i;});
   }
   until([]{return terminal_turns>=100;});
   assert(voice_begin==100&&voice_end==100&&tts_calls==100&&play_ends==100&&http_calls==300&&terminal_turns==100);
   rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);
   std::puts("PASS 100 rapid PTT turns across playback completion/cleanup; no dropped starts, all replies finished");return 0;
 }

 assert(rio_rtos_post({RioInputKind::Plus,0}));until([]{return alert_on>0&&panel_updates>0;});
 until([]{return clock_updates>0;});assert(gps_start_count==0);gps_request=RIO_GPS_LOCAL;until([]{return gps_start_count==1&&gps_submit_count>0;});++test_generation;until([]{return gps_stop_count==1&&gps_start_count==2;});gps_request=RIO_GPS_NONE;until([]{return gps_stop_count==2;});auto submitted=gps_submit_count.load();vTaskDelay(150);assert(gps_submit_count==submitted);if(!invalid_prefs)until([]{return fitness_saved>0;});else assert(fitness_saved==0&&fitness_status_error);
 if(!invalid_prefs)until([]{return storage_writes>0;});else assert(storage_writes==0);
 // The queue must deliver ordinary input on the UI task, not the producer.
 assert(rio_rtos_post({RioInputKind::CrownClick,0}));until([]{return crown_count>0;});
 // Real voice core: capture fixed sample data, release, ASR/planning fixture stalls only the voice worker.
 assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>0;});vTaskDelay(40);
 assert(rio_rtos_post({RioInputKind::Ptt,0}));until([]{return http_inflight.load();});auto p=poll_count.load();vTaskDelay(65);assert(poll_count.load()>p+3);
 until([]{return got_reply.load();});assert(http_calls>=4&&voice_end==1);until([]{return tts_calls>=2&&play_ends>=2&&tts_subtitle.load();});until([]{return terminal_turns>=1;});
 // The agent reply is already verified before speaker I/O. A physical
 // output failure must retain that reply as text rather than erase it.
 const auto completed=terminal_turns.load();const auto before_failure=play_stopped.load();fail_play=true;
 assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>=2;});vTaskDelay(35);
 assert(rio_rtos_post({RioInputKind::Ptt,0}));until([&]{return terminal_turns>completed&&play_stopped>before_failure;});
 assert(verified_audio_failure.load());fail_play=false;
 // The plan fixture has already performed its simulated operation before
 // losing the HTTP response. No TTS, automatic replay or definite failure.
 auto prior_terminal=terminal_turns.load();auto prior_tts=tts_calls.load();lose_plan_reply=true;
 assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>=3;});vTaskDelay(35);
 assert(rio_rtos_post({RioInputKind::Ptt,0}));until([&]{return terminal_turns>prior_terminal;});
 assert(plan_unknown.load()&&attempted_plan_side_effect==1&&tts_calls==prior_tts);lose_plan_reply=false;
 // Preflight loss after successful ASR, before the plan transport call,
 // remains a definite local unavailable result, not a remote outcome guess.
 prior_terminal=terminal_turns.load();drop_ready_after_asr=true;assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>=4;});vTaskDelay(35);
 assert(rio_rtos_post({RioInputKind::Ptt,0}));until([&]{return terminal_turns>prior_terminal;});
 assert(preflight_failure.load()&&attempted_plan_side_effect==1&&tts_calls==prior_tts);drop_ready_after_asr=false;transport_unready=false;
 // Stop during playback: no later TTS segment should execute. Every segment has its own request ID.
 cancel_play=true;assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>=5;});vTaskDelay(35);
 assert(rio_rtos_post({RioInputKind::Ptt,0}));until([]{return playing_busy.load();});auto before=tts_calls.load();auto stopped_before=play_stopped.load();
 rio_rtos_request_stop();until([&]{return play_stopped>stopped_before;});vTaskDelay(60);assert(tts_calls==before);
 cancel_play=false;
 // Flood navigation; PTT end is not queued and cannot be lost behind full navigation queue.
 assert(rio_rtos_post({RioInputKind::Ptt,1}));until([]{return voice_begin>=6;});for(int i=0;i<400;i++)rio_rtos_post({RioInputKind::CrownTurn,1});
 rio_rtos_request_stop();until([]{return minus_count>1&&voice_end>=6;});
 assert(rio_rtos_stats().dropped_inputs>0);until([]{return sensor_count>0;});
 rio_rtos_shutdown();shim_join();assert(rio_rtos_stats().drained);assert(!rio_rtos_post({RioInputKind::Plus,0}));
 printf("PASS host threaded fixture: scoped GPS start/stop + fitness record persistence/corruption + RTC/settings/alerts; segmented TTS/UTF8 + digest + subtitle; one UI owner; bounded queue overflow; PTT release; real voice core + mocked ASR/plan; UI continues during blocked network; sensor mailbox; cooperative stop; no physical device. UI polls=%u dropped=%u voice events=%u\n",poll_count.load(),rio_rtos_stats().dropped_inputs,rio_rtos_stats().voice_events);
 return 0;
}
