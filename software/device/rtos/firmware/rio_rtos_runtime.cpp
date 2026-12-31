#include "rio_rtos_runtime.h"
#include "rio_aod.h"
#include "rio_alert_tone.h"
#ifdef ARDUINO_ARCH_ESP32
#include "rio_svg_bridge.h"
#include "rio_miniapps_esp.h"
#include "rio_connect_ble.h"
#endif
#include "rio_fitness.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <atomic>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <type_traits>
namespace {
constexpr uint32_t UI_STACK=16384,VOICE_STACK=16384,SENSOR_STACK=6144;
constexpr uint32_t UI_PERIOD_MS=10,UI_IDLE_MS=60,VOICE_PERIOD_MS=5,SENSOR_PERIOD_MS=1000,GPS_PERIOD_MS=50;
constexpr UBaseType_t UI_PRIO=4,VOICE_PRIO=3,SENSOR_PRIO=1;
constexpr BaseType_t UI_CORE=1,VOICE_CORE=0,SENSOR_CORE=1;
constexpr size_t INPUT_QUEUE=24; // bounded input queue; never allocates per event
struct GpsView {uint32_t generation;bool valid;RioGpsFix fix;};
struct FitnessFrame {uint32_t revision;uint8_t record[RIO_FITNESS_RECORD_BYTES];};
struct ClockView {RioUtcSample sample;uint32_t sampled_at;};
struct VoiceView {
 uint32_t epoch,turn,remote;RioVoiceStatus state;
 char status[128],text[512];bool pending;
};
static_assert(std::is_trivially_copyable<RioInputEvent>::value,"Queue item must be POD");
static_assert(std::is_trivially_copyable<VoiceView>::value,"Voice event must own all copied bytes");
RioRtosConfig c{};
std::atomic<bool> once{false},running{false},initialized{false},shutting{false};
std::atomic<bool> gateway_started{false},voice_available{false},start_gate{false};
std::atomic<bool> ui_exited{true},voice_exited{true},sensor_exited{true};
std::atomic<bool> ptt_desired{false},stop_latched{false},wake_latched{false},speaker_alert_requested{false};
std::atomic<bool> prefs_allowed{false},prefs_error{false},panel_available{false},alert_available{false},save_dirty{false};
std::atomic<uint32_t> prefs_writes{0},clock_samples{0};
RioDailySettings boot_settings{};
bool boot_settings_valid=false;
RioDailySettings ui_saved{};
bool ui_saved_valid=false;
uint32_t user_activity=0,last_clock_sync=0,last_power_report=0,ui_gps_generation=0,fitness_revision=0;
RioPowerController power{};RioDeviceTouch original_touch=nullptr;bool suppress_touch=false;
RioGpsSource requested_gps=RIO_GPS_NONE;
std::atomic<uint32_t> gps_command{0},gps_fixes{0},fitness_writes{0};
std::atomic<bool> fitness_allowed{false},fitness_error{false},fitness_dirty{false};
bool fitness_boot_valid=false;FitnessFrame fitness_ui{},fitness_worker{};
bool applied_panel=false,last_panel_awake=true,alert_applied=false,last_vibration=false,last_sound=false;
bool last_offline_cue=false;
uint8_t last_brightness=0;
std::atomic<uint32_t> ticks{0},overruns{0},drops{0},voice_count{0},sensors{0},ui_free{0},voice_free{0},sensor_free{0};
QueueHandle_t inputq=nullptr,voiceq=nullptr,sensorq=nullptr,clockq=nullptr,settingsq=nullptr,gpsq=nullptr,fitnessq=nullptr;
StaticQueue_t input_q_control{},voice_q_control{},sensor_q_control{},clock_q_control{},settings_q_control{},gps_q_control{},fitness_q_control{};
alignas(8) uint8_t input_bytes[INPUT_QUEUE*sizeof(RioInputEvent)]{},voice_bytes[sizeof(VoiceView)]{},sensor_bytes[sizeof(RioSensorSample)]{},clock_bytes[sizeof(ClockView)]{},settings_bytes[sizeof(RioDailySettings)]{},gps_bytes[sizeof(GpsView)]{},fitness_bytes[sizeof(FitnessFrame)]{};
TaskHandle_t ui_task=nullptr,voice_task=nullptr,sensor_task=nullptr;
RioVoice* voice=nullptr; // created before tasks start; lifetime intentionally firmware-bound
uint32_t active_epoch=0,active_turn=0,active_remote=0; // accessed strictly on UI task
bool ptt_applied=false;
template<size_t N>void copy_text(char(&dst)[N],const char* src){
 if(!src){dst[0]=0;return;}size_t n=strnlen(src,N-1);
 if(n==N-1){ // don't cut a UTF8 codepoint; bounded strings from voice parser
   size_t safe=n;while(safe>0&&((uint8_t)src[safe]&0xc0)==0x80)--safe;n=safe;
 }
 memcpy(dst,src,n);dst[n]=0;
}
TickType_t period(uint32_t ms){return std::max<TickType_t>(1,pdMS_TO_TICKS(ms));}
uint32_t ms_tick(TickType_t t){return (uint32_t)(t*portTICK_PERIOD_MS);}
void wait_start(){while(!start_gate.load(std::memory_order_acquire))vTaskDelay(1);}
bool cap_begin(void*,uint32_t rate){return c.voice.bsp.capture_begin&&c.voice.bsp.capture_begin(c.voice.bsp.ctx,rate);}
int cap_read(void*,int16_t* p,size_t n){return c.voice.bsp.capture_read?c.voice.bsp.capture_read(c.voice.bsp.ctx,p,n):-1;}
void cap_end(void*){if(c.voice.bsp.capture_end)c.voice.bsp.capture_end(c.voice.bsp.ctx);}
bool play_begin(void*,uint32_t rate,size_t n){return c.voice.bsp.playback_begin&&c.voice.bsp.playback_begin(c.voice.bsp.ctx,rate,n);}
bool play_write(void*,const int16_t* p,size_t n){return c.voice.bsp.playback_write&&c.voice.bsp.playback_write(c.voice.bsp.ctx,p,n);}
void play_end(void*,bool stopped){if(c.voice.bsp.playback_end)c.voice.bsp.playback_end(c.voice.bsp.ctx,stopped);}
uint32_t bsp_now(void*){return c.voice.bsp.now_ms?c.voice.bsp.now_ms(c.voice.bsp.ctx):ms_tick(xTaskGetTickCount());}
void voice_event(void*,const RioVoiceEvent* e){
 if(!e||!voiceq||!running.load())return;
 VoiceView v{};v.epoch=e->local_epoch;v.turn=e->conversation_id;v.remote=e->remote_epoch;v.state=e->state;v.pending=e->approval_pending;
 copy_text(v.status,e->status);copy_text(v.text,e->text);
 // A single producer owns each complete immutable event. Latest state wins, no raw pointers crossing threads.
 xQueueOverwrite(voiceq,&v);voice_count.fetch_add(1);
}
void stop_voice(){
 if(voice&&active_epoch&&active_turn&&rio_voice_stop(voice,active_epoch,active_turn)){
   // A voice plan can already be awaiting a model despite local audio
   // cancellation. Fence its original backend request as well, best effort.
   char rid[80];snprintf(rid,sizeof rid,"rv-%08lx-%08lx-%08lx-plan",(unsigned long)c.voice.boot_nonce,(unsigned long)active_epoch,(unsigned long)active_turn);
   (void)rio_esp_gateway_cancel_plan(active_remote,rid);
 }
 active_epoch=active_turn=active_remote=0;
}
bool dispatch_voice(int action,uint32_t local,uint32_t remote,uint32_t turn,bool lost,void*){
 if(lost){stop_voice();ptt_desired=false;return true;}
 if(!voice||!voice_available.load())return false;
 if(action==RIO_ACT_TALK_START){
   if(!local||!remote||!turn)return false;
   const auto result=rio_voice_ptt_start(voice,local,turn,remote);
   if(result!=RIO_VOICE_STARTED)return false;
   active_epoch=local;active_turn=turn;active_remote=remote;
   return true;
 }
 if(action==RIO_ACT_TALK_END){
   return active_epoch==local&&active_turn==turn&&active_remote==remote&&rio_voice_ptt_release(voice,local,turn);
 }
 if(action==RIO_ACT_STOP){stop_voice();return true;}
 return false;
}
bool terminal(RioVoiceStatus s){return s==RIO_VOICE_DONE||s==RIO_VOICE_ERROR||s==RIO_VOICE_CANCELLED;}
RioState map_voice(RioVoiceStatus s){
 switch(s){
 case RIO_VOICE_LISTENING:case RIO_VOICE_LIMIT_WAIT_RELEASE:return RIO_LISTENING;
 case RIO_VOICE_TRANSCRIBING:case RIO_VOICE_PLANNING:return RIO_THINKING;
 case RIO_VOICE_SPEAKING:return RIO_SPEAKING;
 default:return RIO_IDLE;
 }
}
void consume_voice(){
 VoiceView v{};if(xQueueReceive(voiceq,&v,0)!=pdPASS)return;
 if(!v.epoch||!v.turn||v.epoch!=active_epoch||v.turn!=active_turn||v.remote!=active_remote||rio_app_conversation_id()!=v.turn)return;
 rio_app_conversation_feedback(v.epoch,v.turn,map_voice(v.state),v.status,v.text,v.state==RIO_VOICE_SPEAKING);
 if(terminal(v.state)){
   rio_app_end_conversation_scoped(v.epoch,v.turn);active_epoch=active_turn=active_remote=0;
   // A terminal event belongs to the previous turn. Never clear the
   // physical button state: a new press may have arrived since completion.
 }
}
bool clock_valid(const RioUtcSample& t){
 return t.utc_seconds>=1704067200LL&&t.utc_seconds<=4102444799LL&&t.offset_minutes>=-720&&t.offset_minutes<=840;
}
void consume_clock(){
 ClockView v{};if(!xQueueReceive(clockq,&v,0)||!clock_valid(v.sample))return;
 // The sensor worker may publish while the UI is drawing. Sample monotonic
 // time after dequeue so sampled_at can never be in our apparent future.
 const uint32_t now=ms_tick(xTaskGetTickCount());
 auto m=rio_app_model();if(!m)return;
 int64_t utc=v.sample.utc_seconds+(now-v.sampled_at)/1000;
 if(!m->civil_time_valid||m->utc_offset_minutes!=v.sample.offset_minutes||
    m->utc_seconds<utc-2||m->utc_seconds>utc+2||now-last_clock_sync>=60000){
  if(rio_app_set_utc_time(utc,v.sample.offset_minutes))last_clock_sync=now;
 }
}
void aod_wake(void*){wake_latched=true;}
bool runtime_touch(int32_t* x,int32_t* y,bool* pressed,void* ctx){
 if(!original_touch||!pressed)return false;
 bool valid=original_touch(x,y,pressed,ctx);if(!valid||!*pressed){suppress_touch=false;return valid;}
 if(c.enable_power_policy&&power.mode!=RioDisplayMode::Active)suppress_touch=true;
 wake_latched=true;if(suppress_touch)*pressed=false;return valid;
}
void fitness_ui_poll(){
 RioGpsSource r=rio_app_fitness_requested_gps();uint32_t generation=rio_app_fitness_requested_generation();if(r!=requested_gps||generation!=ui_gps_generation){
  requested_gps=r;ui_gps_generation=generation;
  gps_command.store(r==RIO_GPS_LOCAL?generation:0,std::memory_order_release);
 }
 GpsView v{};if(xQueueReceive(gpsq,&v,0)==pdPASS&&v.generation==ui_gps_generation&&requested_gps==RIO_GPS_LOCAL)
   rio_app_submit_gps_fix_scoped(RIO_GPS_LOCAL,v.generation,v.valid?&v.fix:nullptr);
 if(fitness_allowed.load()){
   uint32_t revision=rio_app_fitness_revision();
   if(revision!=fitness_revision&&rio_app_fitness_encode(fitness_ui.record,sizeof fitness_ui.record,&fitness_ui.revision)){
    xQueueOverwrite(fitnessq,&fitness_ui);fitness_dirty=true;fitness_revision=fitness_ui.revision;
   }
 }
 rio_app_fitness_storage_status(fitness_allowed.load()&&!fitness_error.load(),fitness_error.load());
}
void update_outputs(uint32_t now){
 auto m=rio_app_model();if(!m)return;
 bool alert=m->alarm_ringing||m->timer_ringing;
#ifdef ARDUINO_ARCH_ESP32
 if(c.companion_clock_set)alert=alert||rio_connect_ringing(now);
#endif
 bool sound=alert&&!m->muted&&m->volume>0;
 bool active=m->speech_active||m->conversation_active||m->state==RIO_APPROVAL||alert||m->flashlight;
 // A previously authorized generic offline cue should be visible even when
 // the idle LCD is dark. Wake once on its rising edge, silently; do not pin
 // the display on, since the cached cue still needs gateway verification.
 const bool offline_cue=m->offline_ringing&&!m->dnd;
 // A fresh online completion/reminder banner also wakes the dark LCD once.
 // Do not hold the display on while an unread item remains in the inbox.
 const bool online_notice=rio_app_take_notice_wake();
 if(active||(offline_cue&&!last_offline_cue)||online_notice)user_activity=now;
 last_offline_cue=offline_cue;
 bool awake=active||!c.idle_timeout_ms||now-user_activity<c.idle_timeout_ms;
 uint8_t brightness=m->flashlight?100:m->brightness;
 if(c.enable_power_policy&&panel_available.load()){
   auto result=rio_power_tick(&power,now,user_activity==now,active,brightness);
   awake=result.wake_panel;brightness=result.brightness_pct;
   if(!rio_aod_update(result.mode==RioDisplayMode::Aod,m->time,m->civil_time_valid?uint32_t(m->utc_seconds/60):now/60000,aod_wake,nullptr)){
     c.enable_power_policy=false;awake=true;brightness=m->brightness;rio_aod_update(false,nullptr,0,nullptr,nullptr);
   }
   if(c.power_report&&now-last_power_report>=1000){last_power_report=now;c.power_report(c.board_ctx,&power.stats);}
 }
 if(panel_available.load()&&(!applied_panel||awake!=last_panel_awake||brightness!=last_brightness)){
  applied_panel=true;last_panel_awake=awake;last_brightness=brightness;
  if(!c.panel_output(c.board_ctx,awake,brightness)){panel_available=false;rio_aod_update(false,nullptr,0,nullptr,nullptr);}
 }
 if(alert_available.load()&&(!alert_applied||alert!=last_vibration||sound!=last_sound)){
  alert_applied=true;last_vibration=alert;last_sound=sound;
  if(c.shared_speaker_alert)speaker_alert_requested.store(sound,std::memory_order_release);
  else if(!c.alert_output(c.board_ctx,sound,alert)){
   // Driver must guarantee outputs off on error and during cancellation.
   alert_available=false;
  }
 }
 if(prefs_allowed.load()){
  const auto s=rio_app_get_daily_settings();
  if(rio_daily::prefs_valid(s)&&(!ui_saved_valid||!rio_daily::prefs_equal(s,ui_saved))){
   xQueueOverwrite(settingsq,&s);save_dirty=true;ui_saved=s;ui_saved_valid=true;
  }
 }
 rio_app_set_daily_capabilities(panel_available.load(),alert_available.load(),prefs_allowed.load()&&!prefs_error.load(),prefs_error.load());
}
void input_dispatch(RioInputEvent e){
 switch(e.kind){
 case RioInputKind::CrownClick:rio_app_input_crown_click();break;
 case RioInputKind::CrownTurn:if(e.value)rio_app_input_crown_turn(e.value);break;
 case RioInputKind::Plus:rio_app_input_plus();break;
 case RioInputKind::Minus:rio_app_input_minus();break;
 default:break;
 }
}
void ui_main(void*){
 wait_start();if(!running.load()){ui_exited=true;vTaskDelete(nullptr);return;}
 original_touch=c.device.touch;c.device.touch=original_touch?runtime_touch:nullptr;
 #ifdef ARDUINO_ARCH_ESP32
 if(c.svg_asset_read&&rio_svg_native::asset_count){const auto&a=rio_svg_native::assets[rio_svg_native::asset_count-1];if(c.svg_asset_bytes==size_t(a.offset)+a.compressed_size)rio_svg_bridge::configure(c.svg_asset_read,c.svg_asset_ctx);}
 #endif
 const bool ok=rio_device_init(&c.device);initialized.store(ok);
 if(!ok){running=false;shutting=true;ui_exited=true;vTaskDelete(nullptr);return;}
#ifdef ARDUINO_ARCH_ESP32
 if(c.mini_public_key&&rio_miniapps_esp_configure(c.mini_public_key)&&c.mini_package&&c.mini_package_bytes)
  rio_miniapps_esp_offer(c.mini_package,c.mini_package_bytes);
#endif
 rio_esp_gateway_bind_voice(dispatch_voice,nullptr);
 if(boot_settings_valid&&!rio_app_set_daily_settings(boot_settings)){prefs_error=true;prefs_allowed=false;}
 ui_saved=rio_app_get_daily_settings();ui_saved_valid=true; // do not write defaults at boot
 if(prefs_allowed.load()&&!rio_app_model()->onboarding_done)rio_app_dispatch(RIO_ACT_OPEN_ONBOARDING,0,nullptr);
 if(fitness_boot_valid&&!rio_app_fitness_restore(fitness_ui.record,sizeof fitness_ui.record)){fitness_allowed=false;fitness_error=true;}
 fitness_revision=rio_app_fitness_revision();
 rio_app_set_gps_sources(c.gps_sources);rio_app_fitness_storage_status(fitness_allowed.load()&&!fitness_error.load(),fitness_error.load());
 if(c.enable_power_policy&&!rio_power_init(&power,c.power,ms_tick(xTaskGetTickCount())))c.enable_power_policy=false;
 if(c.enable_gateway)gateway_started.store(rio_esp_gateway_start(c.gateway));
 #ifdef ARDUINO_ARCH_ESP32
 if(c.companion_clock_set)rio_connect_ui_begin({c.companion_clock_set,c.shared_speaker_alert});
 #endif
 TickType_t last=xTaskGetTickCount(),wake=last;user_activity=ms_tick(last);
 while(running.load()){
   const TickType_t now=xTaskGetTickCount();const uint32_t elapsed=ms_tick(now-last);last=now;
   if(stop_latched.exchange(false)){
     user_activity=ms_tick(now);
     // cancel desired recording before dispatching minus; existing app stops voice before tasks.
     // The producer already cleared the desired state; a later press
     // must not be erased by consuming an older stop notification.
     rio_app_input_minus();
     if(ptt_applied){rio_app_input_talk(false);ptt_applied=false;}
   }
   // Retire the previous turn before dispatching a new button press.
   consume_voice();
   // PTT remains a state, not a lossy queue edge. A new press that lands
   // during the previous worker's cleanup stays pending until the worker
   // is idle. Releasing while busy cancels the pending press, not a future
   // recording. An already-applied release is never delayed.
   const bool desired=ptt_desired.load(std::memory_order_acquire);
   if(desired!=ptt_applied&&(!desired||!voice||!rio_voice_busy(voice))){
     user_activity=ms_tick(now);ptt_applied=desired;rio_app_input_talk(desired);
   }
   if(wake_latched.exchange(false)){user_activity=ms_tick(now);if(c.wake)c.wake(c.sensor_ctx);}
   RioInputEvent e{};bool first_wake=c.enable_power_policy&&power.mode!=RioDisplayMode::Active;
   for(unsigned i=0;i<8&&xQueueReceive(inputq,&e,0)==pdPASS;++i){user_activity=ms_tick(now);if(!first_wake||e.kind==RioInputKind::Minus)input_dispatch(e);}
   if(gateway_started.load()){
     rio_esp_gateway_poll();
     if(!rio_esp_gateway_worker_active())gateway_started=false;
   }
   // A startup/worker failure leaves the owner offline, not in a fake running
   // state. Retry only on a deliberate reconnect request, never in a tight loop.
   if(c.enable_gateway&&!gateway_started.load()&&rio_app_take_reconnect_request())
     gateway_started.store(rio_esp_gateway_start(c.gateway));
   consume_voice();
   RioSensorSample sample{};if(xQueueReceive(sensorq,&sample,0)==pdPASS){
     if(sample.awake){user_activity=ms_tick(now);if(c.wake)c.wake(c.sensor_ctx);}
     if(c.enable_power_policy)rio_power_meter(&power,ms_tick(now),sample.power_valid,sample.battery_mv,sample.discharge_ma);
     if(sample.battery_valid&&sample.battery<=100){sample.local.valid|=RIO_SENSOR_BATTERY;sample.local.battery_pct=sample.battery;}
     auto clean=rio_daily::sanitize(sample.local);
     rio_app_set_local_sensors(&clean);
   }
   // Monotonic elapsed drives local timers even after a long scheduler gap;
   // graphics advancement is bounded and the BSP RTC is reconciled below.
   if(elapsed<=60000)rio_device_poll(elapsed);else rio_device_reconcile_elapsed(elapsed);
   consume_clock();fitness_ui_poll();
#ifdef ARDUINO_ARCH_ESP32
   if(c.companion_clock_set){
    auto* m=rio_app_model();
    if(m&&rio_connect_ui_poll(ms_tick(now),(m->local_sensors.valid&RIO_SENSOR_BATTERY)!=0,m->local_sensors.battery_pct,m->civil_time_valid?m->utc_seconds:0,alert_available.load()&&!m->muted&&m->volume>0&&!m->speech_active&&!m->conversation_active))user_activity=ms_tick(now);
   }
#endif
   update_outputs(ms_tick(now));
   ticks.fetch_add(1);ui_free.store(uxTaskGetStackHighWaterMark(nullptr));
   if(ms_tick(xTaskGetTickCount()-now)>UI_PERIOD_MS)overruns.fetch_add(1);
   // Overrun handling explicitly yields; do not spin to catch up with missed frames.
   const uint32_t cadence=c.enable_power_policy&&power.mode!=RioDisplayMode::Active?UI_IDLE_MS:UI_PERIOD_MS;
   if(xTaskGetTickCount()-wake>=period(cadence))wake=xTaskGetTickCount();
   vTaskDelayUntil(&wake,period(cadence));
 }
 #ifdef ARDUINO_ARCH_ESP32
 if(c.companion_clock_set)rio_connect_ui_end();
 #endif
 stop_voice();gps_command.store(0);rio_aod_update(false,nullptr,0,nullptr,nullptr);
 speaker_alert_requested=false;
 if(c.alert_output)c.alert_output(c.board_ctx,false,false);
 if(c.panel_output)c.panel_output(c.board_ctx,false,last_brightness?last_brightness:25);
 rio_esp_gateway_stop();rio_esp_gateway_bind_voice(nullptr,nullptr);
 gateway_started=false;ui_exited=true;vTaskDelete(nullptr);
}
void voice_main(void*){
 wait_start();if(!running.load()){voice_exited=true;vTaskDelete(nullptr);return;}
 const auto& bsp=c.voice.bsp;
 const RioAudioOutput speaker{bsp.ctx,bsp.playback_begin,bsp.playback_write,bsp.playback_end};
 RioAlertTone tone{};
 while(running.load()||(voice&&rio_voice_busy(voice))){
   // Exactly one speaker owner. A newly requested voice turn waits until
   // music/tone has released its channel, then starts on the next worker tick.
   const bool voice_wait=voice&&(rio_voice_busy(voice)||ptt_desired.load(std::memory_order_acquire));
   const bool alert=c.shared_speaker_alert&&running.load()&&!voice_wait&&speaker_alert_requested.load(std::memory_order_acquire);
   if(!alert)tone.stop(speaker);
   rio_local_poll(!running.load()||voice_wait||alert);
   if(alert&&!tone.poll(true,speaker)){
    speaker_alert_requested=false;alert_available=false;
   }
   if(voice&&!tone.active&&rio_local_view().state!=RioPlayState::Playing)rio_voice_worker_poll(voice);
   voice_free.store(uxTaskGetStackHighWaterMark(nullptr));
   vTaskDelay(period(VOICE_PERIOD_MS));
 }
 tone.stop(speaker);rio_local_shutdown();
 voice_exited=true;voice_available=false;vTaskDelete(nullptr);
}
void sensor_main(void*){
 wait_start();if(!running.load()){sensor_exited=true;vTaskDelete(nullptr);return;}
 TickType_t wake=xTaskGetTickCount();uint32_t last=ms_tick(wake)-SENSOR_PERIOD_MS,last_gps=0;bool gps_active=false;
 unsigned prefs_failures=0,fitness_failures=0;
 while(running.load()||!ui_exited.load()||save_dirty.load()||fitness_dirty.load()){
  bool live=running.load();uint32_t now=ms_tick(xTaskGetTickCount());
  uint32_t command=live?gps_command.load(std::memory_order_acquire):0;
  if(command!=last_gps){if(gps_active){c.gps_stop(c.gps_ctx);gps_active=false;}last_gps=command;
    if(command&&c.gps_start&&c.gps_poll&&c.gps_stop){
     gps_active=c.gps_start(c.gps_ctx);if(!gps_active){GpsView v{command,false,{}};xQueueOverwrite(gpsq,&v);}
    }
  }
  if(gps_active){GpsView v{command,true,{}};auto result=c.gps_poll(c.gps_ctx,&v.fix);
   if(result==RioGpsPoll::Fix&&rio_fitness::valid_fix(v.fix)){xQueueOverwrite(gpsq,&v);gps_fixes.fetch_add(1);}
   else if(result==RioGpsPoll::Fault){c.gps_stop(c.gps_ctx);gps_active=false;v.valid=false;xQueueOverwrite(gpsq,&v);}
  }
  if(!live||now-last>=SENSOR_PERIOD_MS){
   last=now;RioDailySettings settings{};
   if(save_dirty.exchange(false)&&xQueueReceive(settingsq,&settings,0)==pdPASS&&prefs_allowed.load()){
    uint8_t record[RIO_DAILY_RECORD_BYTES]{};
    if(rio_daily::prefs_encode(settings,record,sizeof record)&&c.save_settings&&c.save_settings(c.board_ctx,record,sizeof record)){
     prefs_writes.fetch_add(1);prefs_failures=0;prefs_error=false;
    }else{
     prefs_error=true;
     // Retry only a few times at the existing sensor cadence. The queue is
     // latest-value-only: a newer user setting must win over the failed one.
     // Sending (not overwriting) leaves any newer queued record intact.
     if(++prefs_failures>=3)prefs_allowed=false;
     else{(void)xQueueSend(settingsq,&settings,0);save_dirty=true;}
    }
   }
   if(fitness_dirty.exchange(false)&&xQueueReceive(fitnessq,&fitness_worker,0)==pdPASS&&fitness_allowed.load()){
    if(rio_fitness::valid_record(fitness_worker.record,sizeof fitness_worker.record)&&c.save_fitness&&c.save_fitness(c.board_ctx,fitness_worker.record,sizeof fitness_worker.record)){
     fitness_writes.fetch_add(1);fitness_failures=0;fitness_error=false;
    }else{
     fitness_error=true;
     // Same bounded recovery as settings, but keep the 6 KiB record in the
     // existing static mailbox/worker buffer, never on the sensor stack.
     if(++fitness_failures>=3)fitness_allowed=false;
     else{(void)xQueueSend(fitnessq,&fitness_worker,0);fitness_dirty=true;}
    }
   }
   if(live&&c.read_clock){ClockView t{};if(c.read_clock(c.board_ctx,&t.sample)&&clock_valid(t.sample)){t.sampled_at=ms_tick(xTaskGetTickCount());xQueueOverwrite(clockq,&t);clock_samples.fetch_add(1);}}
   RioSensorSample v{};if(live&&c.read_sensor&&c.read_sensor(c.sensor_ctx,&v)){if(v.battery_valid&&v.battery>100)v.battery_valid=false;xQueueOverwrite(sensorq,&v);sensors.fetch_add(1);}
  }
  sensor_free.store(uxTaskGetStackHighWaterMark(nullptr));
  if(xTaskGetTickCount()-wake>=period(GPS_PERIOD_MS))wake=xTaskGetTickCount();
  vTaskDelayUntil(&wake,period(GPS_PERIOD_MS));
 }
 if(gps_active)c.gps_stop(c.gps_ctx);
 sensor_exited=true;vTaskDelete(nullptr);
}
}
bool rio_rtos_start(const RioRtosConfig& in){
 bool expected=false;if(!once.compare_exchange_strong(expected,true))return false;
 c=in;
 if(c.idle_timeout_ms>600000)c.idle_timeout_ms=600000;
 panel_available=bool(c.panel_output);
 c.shared_speaker_alert=c.shared_speaker_alert&&!c.alert_output&&c.voice.bsp.playback_begin&&c.voice.bsp.playback_write&&c.voice.bsp.playback_end;
 alert_available=bool(c.alert_output)||c.shared_speaker_alert;
 c.gps_sources&=uint8_t(RIO_GPS_LOCAL|RIO_GPS_PAIRED);
 if(!c.gps_start||!c.gps_poll||!c.gps_stop)c.gps_sources&=~RIO_GPS_LOCAL;
 if(c.load_fitness&&c.save_fitness){
  auto result=c.load_fitness(c.board_ctx,fitness_ui.record,sizeof fitness_ui.record);
  fitness_boot_valid=result==RioPrefsLoad::Read&&rio_fitness::valid_record(fitness_ui.record,sizeof fitness_ui.record);
  fitness_allowed=result==RioPrefsLoad::Missing||fitness_boot_valid;fitness_error=!fitness_allowed.load();
 }
 if(c.load_settings&&c.save_settings){
  uint8_t record[RIO_DAILY_RECORD_BYTES]{};
  auto result=c.load_settings(c.board_ctx,record,sizeof record);
  boot_settings_valid=result==RioPrefsLoad::Read&&rio_daily::prefs_decode(record,sizeof record,boot_settings);
  prefs_allowed=result==RioPrefsLoad::Missing||boot_settings_valid;
  prefs_error=!prefs_allowed.load();
 }
 inputq=xQueueCreateStatic(INPUT_QUEUE,sizeof(RioInputEvent),input_bytes,&input_q_control);
 voiceq=xQueueCreateStatic(1,sizeof(VoiceView),voice_bytes,&voice_q_control);
 sensorq=xQueueCreateStatic(1,sizeof(RioSensorSample),sensor_bytes,&sensor_q_control);
 clockq=xQueueCreateStatic(1,sizeof(ClockView),clock_bytes,&clock_q_control);
 settingsq=xQueueCreateStatic(1,sizeof(RioDailySettings),settings_bytes,&settings_q_control);
 gpsq=xQueueCreateStatic(1,sizeof(GpsView),gps_bytes,&gps_q_control);fitnessq=xQueueCreateStatic(1,sizeof(FitnessFrame),fitness_bytes,&fitness_q_control);
 if(!inputq||!voiceq||!sensorq||!clockq||!settingsq||!gpsq||!fitnessq){shutting=true;return false;}
 if(c.enable_voice&&c.enable_gateway){
   RioVoiceConfig v=c.voice;
   // Only wire real callbacks, unavailable means absent; don't fabricate sensor/audio functionality.
   if(v.bsp.capture_begin&&v.bsp.capture_read&&v.bsp.capture_end){
     v.bsp.ctx=nullptr;v.bsp.capture_begin=cap_begin;v.bsp.capture_read=cap_read;v.bsp.capture_end=cap_end;
     if(c.voice.bsp.playback_begin&&c.voice.bsp.playback_write&&c.voice.bsp.playback_end){v.bsp.playback_begin=play_begin;v.bsp.playback_write=play_write;v.bsp.playback_end=play_end;}
     else v.bsp.playback_begin=nullptr,v.bsp.playback_write=nullptr,v.bsp.playback_end=nullptr;
     v.bsp.event=voice_event;v.bsp.now_ms=bsp_now;voice=rio_voice_create(&v);
   }
 }
 running.store(true);
 bool ok=true;
 // Start worker tasks before releasing gate. If any create fails, all created tasks exit harmlessly.
 const auto& speaker=c.voice.bsp;
 const bool local=rio_local_configure(c.local_tracks,c.local_track_count,
   {speaker.ctx,speaker.playback_begin,speaker.playback_write,speaker.playback_end});
 if(voice||local||c.shared_speaker_alert){
   voice_exited=false;
   if(xTaskCreatePinnedToCore(voice_main,"rio-voice",VOICE_STACK,nullptr,VOICE_PRIO,&voice_task,VOICE_CORE)!=pdPASS){ok=false;voice_exited=true;}
   else voice_available=(voice!=nullptr);
 }
 if(c.read_sensor||c.read_clock||prefs_allowed.load()||fitness_allowed.load()||(c.gps_sources&RIO_GPS_LOCAL)){sensor_exited=false;if(xTaskCreatePinnedToCore(sensor_main,"rio-sensor",SENSOR_STACK,nullptr,SENSOR_PRIO,&sensor_task,SENSOR_CORE)!=pdPASS){ok=false;sensor_exited=true;}}
 ui_exited=false;if(xTaskCreatePinnedToCore(ui_main,"rio-ui",UI_STACK,nullptr,UI_PRIO,&ui_task,UI_CORE)!=pdPASS){ok=false;ui_exited=true;}
 if(!ok){running=false;shutting=true;voice_available=false;}
 start_gate.store(true,std::memory_order_release);
 return ok;
}
bool rio_rtos_post(RioInputEvent e){
 if(!running.load()||!initialized.load())return false;
 if(e.kind==RioInputKind::Ptt){ptt_desired.store(e.value!=0,std::memory_order_release);return true;}
 if(e.kind==RioInputKind::Wake){wake_latched.store(true);return true;}
 if(e.kind==RioInputKind::Minus&&ptt_desired.load()){ptt_desired=false;stop_latched=true;return true;}
 if(e.kind!=RioInputKind::CrownClick&&e.kind!=RioInputKind::CrownTurn&&e.kind!=RioInputKind::Plus&&e.kind!=RioInputKind::Minus)return false;
 if(xQueueSend(inputq,&e,0)==pdPASS)return true;
 drops.fetch_add(1);
 if(e.kind==RioInputKind::Minus){stop_latched.store(true);return true;}
 return false;
}
bool rio_rtos_board_emit(void*,RioBoardInput b){
 switch(b.kind){
  case RioBoardEvent::CrownClick:return rio_rtos_post({RioInputKind::CrownClick,b.value});
  case RioBoardEvent::CrownTurn:return rio_rtos_post({RioInputKind::CrownTurn,b.value});
  case RioBoardEvent::Plus:return rio_rtos_post({RioInputKind::Plus,b.value});
  case RioBoardEvent::Minus:return rio_rtos_post({RioInputKind::Minus,b.value});
  case RioBoardEvent::Ptt:return rio_rtos_post({RioInputKind::Ptt,b.value});
  case RioBoardEvent::Wake:return rio_rtos_post({RioInputKind::Wake,b.value});
  default:return false;
 }
}
void rio_rtos_request_stop(){if(running.load()){ptt_desired=false;stop_latched.store(true);}}
void rio_rtos_shutdown(){shutting=true;ptt_desired=false;running.store(false);}
RioRtosStats rio_rtos_stats(){return {ticks.load(),overruns.load(),drops.load(),voice_count.load(),sensors.load(),ui_free.load(),voice_free.load(),sensor_free.load(),initialized.load(),gateway_started.load(),voice_available.load(),shutting.load(),ui_exited.load()&&voice_exited.load()&&sensor_exited.load()&&!rio_esp_gateway_worker_active(),prefs_allowed.load()&&!prefs_error.load(),prefs_error.load(),panel_available.load(),alert_available.load(),prefs_writes.load(),clock_samples.load(),fitness_writes.load(),gps_fixes.load(),fitness_allowed.load()&&!fitness_error.load(),fitness_error.load()};}
