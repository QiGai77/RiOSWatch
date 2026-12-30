#include "rio_daily.h"
#include "rio_local_music.h"
static_assert(!rio_daily::stopwatch_limit_reached(359999, 98));
static_assert(rio_daily::stopwatch_limit_reached(359999, 99));
static_assert(rio_daily::stopwatch_limit_reached(360000, 0));
static_assert(!rio_music_control_enabled(false, false, false));
static_assert(!rio_music_control_enabled(true, true, true));
static_assert(rio_music_control_enabled(true, false, true));
static_assert(rio_music_control_enabled(true, true, false));
#include "rio_app.h"
#include "rio_host.h"
#include "rio_chat_text.h"
#include "rio_local_music.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <vector>
#include <utility>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static void tick(uint32_t ms){rio_app_tick(ms);}
static uint32_t enc(RioApp a,unsigned op){return uint32_t(a)<<16|op;}
static void act(RioAction a,uint32_t v=0){rio_app_dispatch(a,v,nullptr);rio_host::advance(60,tick);}
static void op(RioApp a,unsigned v){act(RIO_ACT_APP_ACTION,enc(a,v));}
static void app(RioApp a){act(RIO_ACT_DETAIL,a);}
static std::vector<std::pair<RioAction,uint32_t>> calls;
static void hook(RioAction a,uint32_t v,void*){calls.emplace_back(a,v);}
static lv_obj_t* label_prefix(lv_obj_t* o,const char* text){
 if(lv_obj_check_type(o,&lv_label_class)&&!std::strncmp(lv_label_get_text(o),text,std::strlen(text)))return o;
 for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* child=label_prefix(lv_obj_get_child(o,i),text))return child;
 return nullptr;
}
int main(int argc,char** argv){
 using namespace rio_host;
 auto out=std::filesystem::path(argc>1?argv[1]:"daily-preview");std::filesystem::create_directories(out);
 RioDailySettings saved{69,1,1,85,1,420,20001},got{};uint8_t record[RIO_DAILY_RECORD_BYTES];
 CHECK(rio_daily::prefs_encode(saved,record,sizeof record));CHECK(rio_daily::prefs_decode(record,sizeof record,got));CHECK(rio_daily::prefs_equal(saved,got));
 for(unsigned n=0;n<12;++n){
  saved.appearance=uint8_t(n);
  CHECK(rio_daily::prefs_encode(saved,record,sizeof record));
  CHECK(rio_daily::prefs_decode(record,sizeof record,got)&&got.appearance==n);
 }
 record[3]='2';record[11]=0;rio_daily::put32(record+16,rio_daily::crc32(record,16));
 CHECK(rio_daily::prefs_decode(record,sizeof record,got)&&got.appearance==0);
 record[4]^=1;CHECK(!rio_daily::prefs_decode(record,sizeof record,got));CHECK(!rio_daily::prefs_encode(saved,record,sizeof record-1));
 RioCalc c{};rio_daily::calc_reset(c);rio_daily::calc_press(c,6);rio_daily::calc_press(c,RIO_CALC_MUL);rio_daily::calc_press(c,7);rio_daily::calc_press(c,RIO_CALC_EQ);CHECK(!std::strcmp(c.display,"42"));
 rio_daily::calc_press(c,RIO_CALC_DIV);rio_daily::calc_press(c,0);rio_daily::calc_press(c,RIO_CALC_EQ);CHECK(c.failed&&!std::strcmp(c.display,"Error"));
 rio_daily::calc_press(c,3);CHECK(!std::strcmp(c.display,"3"));
 CHECK(init());rio_app_init_profile(false,RIO_PROFILE_WAVESHARE_146);CHECK(rio_app_set_utc_time(1798280640LL,480));
 // A command sampled at the end of a delayed UI tick cannot change the
 // elapsed interval that happened before the command. Charge existing timers
 // up to a pause/lap, not a newly started/resumed timer for the prior interval.
 app(RIO_APP_TIMER);rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,2),nullptr);rio_app_tick(0);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,1),nullptr);rio_app_tick(5000);CHECK(rio_app_model()->timer_running&&rio_app_model()->timer_seconds==300);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,1),nullptr);rio_app_tick(2000);CHECK(!rio_app_model()->timer_running&&rio_app_model()->timer_seconds==298);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,1),nullptr);rio_app_tick(5000);CHECK(rio_app_model()->timer_running&&rio_app_model()->timer_seconds==298);
 rio_app_tick(1000);CHECK(rio_app_model()->timer_seconds==297);rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,2),nullptr);rio_app_tick(0);
 app(RIO_APP_STOPWATCH);rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,2),nullptr);rio_app_tick(0);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,1),nullptr);rio_app_tick(4000);CHECK(rio_app_model()->stopwatch_running&&rio_app_model()->stopwatch_seconds==0);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,3),nullptr);rio_app_tick(1230);CHECK(rio_app_model()->stopwatch_lap_count==1&&rio_app_model()->stopwatch_laps[0]==123);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,1),nullptr);rio_app_tick(2000);CHECK(!rio_app_model()->stopwatch_running&&rio_app_model()->stopwatch_seconds==3&&rio_app_model()->stopwatch_centi==23);CHECK(snapshot((out/"waveshare-stopwatch-timing.png").string(),true));
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,2),nullptr);rio_app_tick(0);
 // Long-running stopwatch must saturate at its supported display limit
 // (99:59:59.99), stop honestly, and require reset before starting again.
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,1),nullptr);rio_app_tick(0);
 rio_app_tick(360000150);CHECK(!rio_app_model()->stopwatch_running&&rio_app_model()->stopwatch_seconds==359999&&rio_app_model()->stopwatch_centi==99);
 CHECK(label_prefix(lv_screen_active(),"Limit reached"));auto* limit_start=label_prefix(lv_screen_active(),"Start");CHECK(limit_start&&lv_obj_has_state(lv_obj_get_parent(limit_start),LV_STATE_DISABLED));
 CHECK(snapshot((out/"waveshare-stopwatch-limit.png").string(),true));
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,1),nullptr);rio_app_tick(0);
 CHECK(!rio_app_model()->stopwatch_running&&rio_app_model()->stopwatch_centi==99);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,2),nullptr);rio_app_tick(0);
 CHECK(!rio_app_model()->stopwatch_running&&rio_app_model()->stopwatch_seconds==0&&rio_app_model()->stopwatch_centi==0);
 // Snooze starts at the owner's action, not at the start of the preceding tick.
 auto original_prefs=rio_app_get_daily_settings();auto alarm_prefs=original_prefs;alarm_prefs.alarm_enabled=1;alarm_prefs.alarm_minutes=420;alarm_prefs.last_alarm_day=-1;
 CHECK(rio_app_set_daily_settings(alarm_prefs));CHECK(rio_app_set_utc_time(20800LL*86400+7*3600-1,0));rio_app_tick(1000);CHECK(rio_app_model()->alarm_ringing);
 rio_app_dispatch(RIO_ACT_ISLAND_SNOOZE,0,nullptr);rio_app_tick(5000);CHECK(!rio_app_model()->alarm_ringing);rio_app_tick(295000);CHECK(!rio_app_model()->alarm_ringing);rio_app_tick(5000);CHECK(rio_app_model()->alarm_ringing);
 rio_app_dispatch(RIO_ACT_APP_ACTION,enc(RIO_APP_ALARM,5),nullptr);rio_app_tick(0);CHECK(rio_app_set_daily_settings(original_prefs));rio_app_init(false);CHECK(rio_app_set_utc_time(1798280640LL,480));
 app(RIO_APP_CALCULATOR);
 tap(110,186,tick); // 7
 tap(350,244,tick); // multiply
 tap(190,302,tick); // 2
 tap(270,360,tick); // equals
 CHECK(!std::strcmp(rio_app_model()->calc.display,"14"));CHECK(snapshot((out/"calculator.png").string()));
 app(RIO_APP_FLASHLIGHT);tap(233,382,tick);CHECK(rio_app_model()->flashlight);CHECK(snapshot((out/"flashlight.png").string()));act(RIO_ACT_HOME);CHECK(!rio_app_model()->flashlight);
 app(RIO_APP_CONTROLS);auto brightness=rio_app_model()->brightness;tap(350,193,tick);CHECK(rio_app_model()->brightness==brightness);
 rio_app_set_daily_capabilities(true,true,true,false);advance(100,tick);tap(350,193,tick);CHECK(rio_app_model()->brightness==brightness+10);
 tap(313,267,tick);CHECK(rio_app_model()->dnd);tap(150,265,tick);CHECK(rio_app_model()->muted);CHECK(snapshot((out/"quick-controls.png").string()));
 RioLocalSensors sample{};sample.valid=RIO_SENSOR_BATTERY|RIO_SENSOR_CHARGING|RIO_SENSOR_ACCEL|RIO_SENSOR_NOISE|RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS;
 sample.battery_pct=78;sample.charging=true;sample.accel_z_g=1;sample.noise_dbfs=-24;sample.heart_bpm=72;sample.spo2_pct=98;sample.steps_today=1234;
 // Synthetic fixture deliberately injected only to test local sensor pathway.
 rio_app_set_local_sensors(&sample);CHECK(rio_app_model()->local_sensors.valid==sample.valid);
 app(RIO_APP_HEALTH);CHECK(snapshot((out/"health-injected-fixture.png").string()));
 sample.heart_bpm=NAN;sample.spo2_pct=101;rio_app_set_local_sensors(&sample);CHECK(!(rio_app_model()->local_sensors.valid&(RIO_SENSOR_HEART|RIO_SENSOR_SPO2)));
 rio_app_tick(5000);CHECK(!rio_app_model()->local_sensors.valid);CHECK(snapshot((out/"health-unavailable.png").string()));
 CHECK(rio_app_set_service_session(hook,nullptr,true,1));
 RioWatchServices svc{};svc.music_volume=255;svc.music_position_ms=-1;svc.calendar_status=RIO_DATA_AVAILABLE;svc.calendar_count=1;svc.calendar[0]={ "Fixture meeting",1798280700LL,1798281000LL };
 CHECK(rio_app_set_watch_services_scoped(1,1,&svc));
 app(RIO_APP_CALENDAR);refresh();
 auto calendar_ring=[](){unsigned n=0;for(int y=345;y<366;++y)for(int x=406;x<426;++x){const uint16_t p=framebuffer()[y*RIO_W+x];if((p&31)>22&&((p>>5)&63)>30)++n;}return n;};
 const auto ring_month=calendar_ring();CHECK(ring_month>10);
 tap(233,407,tick);CHECK(rio_app_model()->calendar_agenda);refresh();
 // Empty agenda scroll viewport must not paint an opaque rectangular
 // hole into the circular progress ring. Real framebuffer continuity.
 CHECK(calendar_ring()>=ring_month*9/10);CHECK(snapshot((out/"agenda-fixture.png").string()));CHECK(snapshot((out/"agenda-fixture-412.png").string(),true));
 // Losing trusted civil time must not label a stale timezone-adjusted value UTC.
 CHECK(label_prefix(lv_screen_active(),"12/26  18:25 local"));rio_app_set_clock(nullptr,nullptr);advance(30,tick);
 CHECK(label_prefix(lv_screen_active(),"12/26  10:25 UTC"));CHECK(rio_app_set_utc_time(1798280640LL,480));advance(30,tick);
 tap(233,397,tick);CHECK(!rio_app_model()->calendar_agenda);
 app(RIO_APP_WEATHER);tap(233,389,tick);CHECK(!calls.empty()&&calls.back()==std::make_pair(RIO_ACT_APP_ACTION,enc(RIO_APP_WEATHER,1)));
 // Restored alarm day prevents repeated alarm within that minute after reboot.
 auto prefs=rio_app_get_daily_settings();prefs.alarm_enabled=1;prefs.alarm_minutes=7*60;prefs.last_alarm_day=20000;
 CHECK(rio_app_set_daily_settings(prefs));CHECK(rio_app_set_utc_time(20000LL*86400+7*3600+15,0));rio_app_tick(1000);CHECK(!rio_app_model()->alarm_ringing);
 CHECK(rio_app_set_utc_time(20001LL*86400+7*3600-1,0));rio_app_tick(1000);CHECK(rio_app_model()->alarm_ringing);CHECK(rio_app_get_daily_settings().last_alarm_day==20001);op(RIO_APP_ALARM,5);CHECK(!rio_app_model()->alarm_ringing);
 // A real task completion title wrapped over its body at 412px. Use the
 // actual Waveshare profile and LVGL rectangles, not just a screenshot hash.
 rio_app_init_profile(false,RIO_PROFILE_WAVESHARE_146);
 CHECK(rio_app_set_service_session(hook,nullptr,true,1));
 RioWatchServices notices{};notices.music_volume=255;notices.music_position_ms=-1;
 notices.notifications_status=RIO_DATA_AVAILABLE;notices.notification_count=1;notices.unread=1;
 auto& n=notices.notifications[0];n.id=11;
 std::strcpy(n.title,"Completed: Generate combined-watch.txt");
 std::strcpy(n.body,"Completed in current session; result is available in the requested task.");
 std::strcpy(n.app,"RiOS Agent");std::strcpy(n.received_at,"2026-12-29 08:47");
 CHECK(rio_app_set_watch_services_scoped(1,1,&notices));CHECK(!rio_app_take_notice_wake());app(RIO_APP_NOTIFICATIONS);
 auto* title=label_prefix(lv_screen_active(),"Completed: Generate");
 auto* body=label_prefix(lv_screen_active(),"Completed in current");
 auto* info=label_prefix(lv_screen_active(),"RiOS Agent");
 auto* read=label_prefix(lv_screen_active(),"Mark read");
 CHECK(title&&body&&info&&read);lv_obj_update_layout(lv_screen_active());
 lv_area_t ar_title{},ar_body{},ar_meta{},ar_read{};lv_obj_get_coords(title,&ar_title);lv_obj_get_coords(body,&ar_body);
 lv_obj_get_coords(info,&ar_meta);lv_obj_get_coords(lv_obj_get_parent(read),&ar_read);
 CHECK(ar_title.y2<ar_body.y1&&ar_body.y2<ar_meta.y1&&ar_meta.y2<ar_read.y1);
 CHECK(snapshot((out/"waveshare-notice-layout.png").string()));
 // Numeric UTC timestamps from authenticated gateway JSON are dates, not
 // raw epoch counters. A known offset converts to local; unknown uses UTC.
 CHECK(rio_app_set_utc_time(1798280640LL,480));
 std::strcpy(n.received_at,"1798280640");CHECK(rio_app_set_watch_services_scoped(1,2,&notices));advance(30,tick);
 info=label_prefix(lv_screen_active(),"RiOS Agent");CHECK(info&&std::strstr(lv_label_get_text(info),"12-26 18:24"));
 rio_app_set_clock(nullptr,nullptr);advance(30,tick);
 info=label_prefix(lv_screen_active(),"RiOS Agent");CHECK(info&&std::strstr(lv_label_get_text(info),"12-26 10:24 UTC"));
 std::strcpy(n.received_at,"999999999999999999999999999999");CHECK(rio_app_set_watch_services_scoped(1,3,&notices));advance(30,tick);
 info=label_prefix(lv_screen_active(),"RiOS Agent");CHECK(info&&std::strstr(lv_label_get_text(info),"Arrival time unavailable"));
 // Backlog on initial connect must not wake; only genuinely new unread
 // notices emit a one-shot wake. Repeated snapshots and DND suppress it.
 act(RIO_ACT_HOME);notices.notifications[1]=n;notices.notifications[1].id=12;std::strcpy(notices.notifications[1].title,"Completed: fresh fixture");notices.notification_count=2;notices.unread=2;
 CHECK(rio_app_set_watch_services_scoped(1,4,&notices));advance(30,tick);CHECK(rio_app_take_notice_wake()&&!rio_app_take_notice_wake());
 CHECK(rio_app_set_watch_services_scoped(1,5,&notices));CHECK(!rio_app_take_notice_wake());
 act(RIO_ACT_AGENT_SETTINGS);act(RIO_ACT_TOGGLE_DND);CHECK(rio_app_model()->dnd);
 notices.notifications[1].id=13;CHECK(rio_app_set_watch_services_scoped(1,6,&notices));CHECK(!rio_app_take_notice_wake());
 act(RIO_ACT_TOGGLE_DND);CHECK(!rio_app_model()->dnd);act(RIO_ACT_HOME);
 notices.notifications[1].id=14;CHECK(rio_app_set_watch_services_scoped(1,7,&notices));rio_app_tick(5000);CHECK(!rio_app_take_notice_wake());
 // Filter/unavailability can remove an unread notification from the
 // visible list and later assign a different local id. Stable opaque
 // identity prevents a duplicate wake, but a different notice can wake.
 notices.notifications[1].id=15;notices.notifications[1].wake_identity=0x123456789abcULL;
 CHECK(rio_app_set_watch_services_scoped(1,8,&notices));CHECK(rio_app_take_notice_wake());
 notices.notification_count=1;notices.unread=1;CHECK(rio_app_set_watch_services_scoped(1,9,&notices));
 notices.notifications[1].id=16;notices.notification_count=2;notices.unread=2;
 CHECK(rio_app_set_watch_services_scoped(1,10,&notices));CHECK(!rio_app_take_notice_wake());
 notices.notifications[1].id=17;notices.notifications[1].wake_identity=0x123456789abdULL;
 CHECK(rio_app_set_watch_services_scoped(1,11,&notices));CHECK(rio_app_take_notice_wake());
 // Long live ASR/voice captions must be UTF-8 safe, and a verified terminal
 // reply remains readable in the existing chat even when speaker output fails.
 CHECK(rio_app_set_conversation_active(1,true));auto voice_turn=rio_app_conversation_id();CHECK(voice_turn);
 std::string long_caption;for(int i=0;i<100;++i)long_caption+="语";
 CHECK(rio_app_conversation_feedback(1,voice_turn,RIO_SPEAKING,"Speaking",long_caption.c_str(),true));
 char checked[192]{};CHECK(rio_chat_text::copy(checked,sizeof checked,rio_app_model()->transcript)!=rio_chat_text::Copy::Invalid);
 CHECK(rio_app_conversation_feedback(1,voice_turn,RIO_IDLE,"Reply ready; audio output interrupted","实际回复：音频失败仍可阅读",false));
 CHECK(rio_app_model()->chat_count==1&&rio_app_model()->chat[0].role==RIO_CHAT_RIO&&std::strstr(rio_app_model()->chat[0].text,"实际回复"));
 CHECK(rio_app_conversation_feedback(1,voice_turn,RIO_IDLE,"Reply ready","duplicate terminal",false));CHECK(rio_app_model()->chat_count==1);
 CHECK(rio_app_end_conversation_scoped(1,voice_turn));CHECK(!rio_app_conversation_feedback(1,voice_turn,RIO_IDLE,"Late","duplicate",false));
 act(RIO_ACT_CHAT);CHECK(label_prefix(lv_screen_active(),"实际回复"));CHECK(snapshot((out/"voice-reply-after-audio-error.png").string(),true));
 CHECK(rio_app_set_conversation_active(1,true));voice_turn=rio_app_conversation_id();
 CHECK(rio_app_conversation_feedback(1,voice_turn,RIO_IDLE,"Plan outcome unconfirmed; check Tasks","",false));
 CHECK(rio_app_model()->chat_count==2&&rio_app_model()->chat[1].role==RIO_CHAT_NOTICE&&std::strstr(rio_app_model()->chat[1].text,"Plan outcome unconfirmed"));
 CHECK(rio_app_end_conversation_scoped(1,voice_turn));act(RIO_ACT_CHAT);CHECK(label_prefix(lv_screen_active(),"Plan outcome unconfirmed"));
 CHECK(snapshot((out/"voice-plan-unconfirmed.png").string(),true));
 // Native 412 profile: an external resolution during the local decision
 // must remove the waiting card while keeping the authenticated link alive.
 RioApproval pending{};pending.id=1;pending.expires_in_ms=15000;
 std::strcpy(pending.action,"Read report");std::strcpy(pending.scope,"Gateway inbox: report.txt");
 act(RIO_ACT_TASKS);CHECK(rio_app_set_approval_scoped(1,&pending));advance(30,tick);
 CHECK(rio_app_model()->page==RIO_APPROVAL_DETAIL);
 act(RIO_ACT_REJECT,1);CHECK(rio_app_model()->approval_decision_pending);
 CHECK(rio_app_revoke_approval_scoped(1,1));advance(30,tick);
 CHECK(!rio_app_model()->approval_valid&&rio_app_model()->online);
 CHECK(!rio_app_approval_result(1,1,true));
 pending.id=2;CHECK(rio_app_set_approval_scoped(1,&pending));advance(30,tick);
 CHECK(rio_app_model()->approval.id==2&&!rio_app_model()->approval_decision_pending);
 // The local audio app must render shared speaker ownership truthfully.
 // A disabled Play while voice/alert owns the worker is visible at 412px.
 CHECK(rio_app_revoke_approval_scoped(1,2));
 std::string wav_path=(out/"speaker-owner-fixture.wav").string();uint8_t wav[44+2400]{};
 std::memcpy(wav,"RIFF",4);std::memcpy(wav+8,"WAVEfmt ",8);std::memcpy(wav+36,"data",4);
 auto put=[&](int at,uint32_t value){for(int i=0;i<4;++i)wav[at+i]=uint8_t(value>>(8*i));};
 put(4,2436);put(16,16);put(20,0x10001);put(24,24000);put(28,48000);put(32,0x100002);put(40,2400);
 auto* fp=std::fopen(wav_path.c_str(),"wb");CHECK(fp&&std::fwrite(wav,1,sizeof wav,fp)==sizeof wav&&!std::fclose(fp));
 RioLocalTrack local_track{wav_path.c_str(),"Fixture track","microSD",nullptr,nullptr,0};unsigned music_starts=0;
 CHECK(rio_local_configure(&local_track,1,{&music_starts,[](void* ctx,uint32_t rate,size_t frames){++*static_cast<unsigned*>(ctx);return rate==24000&&frames>0&&frames<=1200;},[](void*,const int16_t*,size_t){return true;},[](void*,bool){}}));
 act(RIO_ACT_APPS);app(RIO_APP_LOCAL_MUSIC);CHECK(rio_app_model()->app==RIO_APP_LOCAL_MUSIC);
 auto* play=label_prefix(lv_screen_active(),LV_SYMBOL_PLAY);CHECK(play&&!lv_obj_has_state(lv_obj_get_parent(play),LV_STATE_DISABLED));
 rio_local_poll(true);advance(250,tick);
 play=label_prefix(lv_screen_active(),LV_SYMBOL_PLAY);
 CHECK(label_prefix(lv_screen_active(),"Speaker busy")&&play&&lv_obj_has_state(lv_obj_get_parent(play),LV_STATE_DISABLED));
 CHECK(snapshot((out/"waveshare-speaker-busy.png").string(),true));
 tap(233,329,tick);rio_local_poll(false);advance(250,tick);CHECK(music_starts==0);
 play=label_prefix(lv_screen_active(),LV_SYMBOL_PLAY);
 CHECK(play&&!lv_obj_has_state(lv_obj_get_parent(play),LV_STATE_DISABLED)&&!label_prefix(lv_screen_active(),"Speaker busy"));
 tap(233,329,tick);rio_local_poll(false);CHECK(music_starts==1&&rio_local_view().state==RioPlayState::Playing);
 // Same speaker gate must be visible in the real home-screen smart
 // island, including when a paused track does not advance its clock.
 rio_local_poll(true);CHECK(rio_local_view().state==RioPlayState::Paused);
 rio_app_init_profile(false,RIO_PROFILE_WAVESHARE_146);advance(250,tick);
 CHECK(label_prefix(lv_screen_active(),"Fixture track"));
 CHECK(label_prefix(lv_screen_active(),"Speaker busy"));
 tap(233,74,tick);advance(250,tick);
 auto* busy=label_prefix(lv_screen_active(),"Busy");
 CHECK(busy&&lv_obj_has_state(lv_obj_get_parent(busy),LV_STATE_DISABLED));
 CHECK(snapshot((out/"waveshare-island-speaker-busy.png").string(),true));
 tap(233,249,tick);rio_local_poll(false);advance(250,tick);
 CHECK(music_starts==1&&rio_local_view().state==RioPlayState::Paused);
 CHECK(!label_prefix(lv_screen_active(),"Speaker busy"));
 auto* resume=label_prefix(lv_screen_active(),LV_SYMBOL_PLAY);
 CHECK(resume&&!lv_obj_has_state(lv_obj_get_parent(resume),LV_STATE_DISABLED));
 tap(233,249,tick);rio_local_poll(false);
 CHECK(music_starts==2&&rio_local_view().state==RioPlayState::Playing);
 rio_local_shutdown();std::filesystem::remove(wav_path);
 CHECK(flush_count()>0);shutdown();
 std::puts("PASS native daily apps touch, calc, flashlight exit, controls, sensor fixture+expiry, agenda, weather dispatch, prefs CRC/alarm replay guard");return 0;
}
