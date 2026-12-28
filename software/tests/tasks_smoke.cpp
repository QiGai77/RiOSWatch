#include "rio_ui.h"
#include "rio_host.h"
#include "rio_smart_island.h"
#include "rio_daily.h"
#include <cstdio>
#include <cstring>
#include <iostream>
#include <vector>
#include <string>
#include <filesystem>
struct Event {RioAction a;uint32_t id;};
static std::vector<Event> events;
static void cb(RioAction a,uint32_t id,void*){events.push_back({a,id});}
#define REQUIRE(x) do {if(!(x)){std::cerr<<"FAIL "<<#x<<" line "<<__LINE__<<'\n';return 1;}}while(0)
static RioTask task(uint32_t id,RioTaskKind k,RioTaskState s,int p,const char* title,const char* sub,uint8_t shots=0,uint8_t files=0){
 RioTask t{};t.id=id;t.kind=k;t.state=s;t.progress=p;std::snprintf(t.title,sizeof t.title,"%s",title);std::snprintf(t.subtitle,sizeof t.subtitle,"%s",sub);t.shots=shots;t.files=files;t.can_stop=s==RIO_TASK_RUNNING;t.can_resume=s==RIO_TASK_PAUSED;return t;
}
int main(int argc,char**argv){
 using namespace rio_host;REQUIRE(init());std::string dir=argc>1?argv[1]:"tasks-preview";std::filesystem::create_directories(dir);
 RioModel m{};m.island_mask=RIO_ISLAND_DEFAULT;m.page=RIO_HOME;m.online=true;m.service_epoch=1;std::strcpy(m.time,"10:24");
 m.task_count=2;m.tasks[0]=task(101,RIO_KIND_CODE,RIO_TASK_RUNNING,62,"Build firmware","rio_apps.cpp",0,1);m.tasks[1]=task(102,RIO_KIND_PCB,RIO_TASK_RUNNING,34,"PCB review","Checking DRC",2,1);
 auto*v=rio_home_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);
 auto snap=[&](const char*name){advance(180);refresh();return snapshot(dir+"/"+name+".png");};
 auto update=[&](){rio_home_refresh(v,&m);advance(80);};REQUIRE(snap("compact-two"));
 tap(345,74);REQUIRE(snap("compact-other"));tap(345,74);
 m.task_count=1;update();REQUIRE(snap("compact-running"));
 tap(233,74);REQUIRE(snap("expanded-running"));
 // A changing identity between press and release must never trigger Stop.
 set_pointer(307,265,true);advance(80);m.tasks[0].id=201;update();set_pointer(307,265,false);advance(100);REQUIRE(events.empty());
 tap(307,265);REQUIRE(events.size()==2&&events.back().a==RIO_ACT_STOP&&events.back().id==201);
 swipe(230,225,230,95,250);REQUIRE(snap("folded"));
 events.clear();m.approval_valid=true;m.approval.id=8;m.approval.expires_in_ms=89500;m.approval.agent_step=1;std::strcpy(m.approval.action,"Run build?");std::strcpy(m.approval.scope,"build app/debug; writes build/ only");update();REQUIRE(snap("compact-approval"));
 tap(233,74);REQUIRE(snap("expanded-approval"));
 set_pointer(233,265,true);advance(100);m.approval.id=9;update();set_pointer(233,265,false);advance(100);REQUIRE(events.empty());
 tap(233,265);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_APPROVAL_VIEW&&events.back().id==9);
 events.clear();tap(233,316);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_ISLAND_REJECT&&events.back().id==9);
 swipe(230,215,230,95,300);m.approval_valid=false;m.tasks[0]=task(301,RIO_KIND_PDF,RIO_TASK_DONE,100,"Course report","Ready for review",0,2);update();REQUIRE(snap("compact-done"));tap(233,74);REQUIRE(snap("expanded-done"));events.clear();tap(158,280);REQUIRE(events.empty()); // dismiss locally, not delete
 m.tasks[0]=task(401,RIO_KIND_CODE,RIO_TASK_FAILED,70,"Flash firmware","flash verify failed");update();REQUIRE(snap("compact-failed"));tap(233,74);REQUIRE(snap("expanded-failed"));tap(307,262);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_TASK_RETRY_DRAFT&&events.back().id==401);
 swipe(230,215,230,95,300);m.tasks[0]=task(501,RIO_KIND_CODE,RIO_TASK_WAITING,0,"Flash firmware","Queued");update();REQUIRE(snap("compact-queued"));
 lv_obj_delete(v);advance(100);m.page=RIO_TASKS;m.tasks[0]=task(601,RIO_KIND_PCB,RIO_TASK_RUNNING,68,"PCB review","Checking DRC",2,1);m.selected_task=601;m.task_detail_open=false;m.task_count=4;
 m.tasks[1]=task(602,RIO_KIND_CODE,RIO_TASK_WAITING,0,"Build firmware","Queued");m.tasks[2]=task(603,RIO_KIND_PDF,RIO_TASK_DONE,100,"Course report","2 files",0,2);m.tasks[3]=task(604,RIO_KIND_CODE,RIO_TASK_FAILED,70,"Flash firmware","flash verify failed");
 v=rio_tasks_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);events.clear();REQUIRE(snap("new-task-center"));
 // Row identity changes while pressed: no task is opened.
 set_pointer(233,123,true);advance(80);m.tasks[0].id=606;rio_tasks_refresh(v,&m);advance(80);set_pointer(233,123,false);advance(100);REQUIRE(events.empty());
 m.tasks[0].id=601;rio_tasks_refresh(v,&m);advance(80);tap(233,123);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_SELECT_TASK&&events[0].id==601);
 m.task_detail_open=true;rio_tasks_refresh(v,&m);advance(80);events.clear();REQUIRE(snap("new-task-detail"));
 tap(157,267);REQUIRE(events.size()==2&&events.back().a==RIO_ACT_FILES&&events.back().id==601);
 lv_obj_delete(v);advance(100);
 // Multi-source smart island; source values are explicit fixtures rather than synthetic production data.
 auto base=[&](){m={};m.page=RIO_HOME;m.online=true;m.island_mask=31;m.service_epoch=1;std::strcpy(m.time,"10:24");};
 base();m.playing=true;m.watch_services.music_status=RIO_DATA_AVAILABLE;m.watch_services.music_selected_valid=true;
 std::strcpy(m.watch_services.music_selected.title,"Midnight City");std::strcpy(m.watch_services.music_selected.artist,"M83");m.watch_services.music_position_ms=102000;m.watch_services.music_selected.duration_ms=243000;
 m.task_count=1;m.tasks[0]=task(701,RIO_KIND_CODE,RIO_TASK_RUNNING,62,"Build firmware","rio_apps.cpp");
 m.timer_running=true;m.timer_seconds=252;m.fitness.state=RIO_WORKOUT_RUNNING;m.fitness.mode=RIO_WORKOUT_RUN;m.fitness.current.id=901;m.fitness.current.distance_valid=true;m.fitness.current.distance_cm=342000;m.fitness.current.active_seconds=1068;m.local_sensors.valid=RIO_SENSOR_HEART;m.local_sensors.heart_bpm=148;
 v=rio_home_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);REQUIRE(snap("smart-multiple-compact"));tap(355,74);REQUIRE(snap("smart-activity-list"));REQUIRE(rio_home_island_turn(v,1));REQUIRE(rio_home_island_click(v));REQUIRE(snap("smart-selected-detail"));
 lv_obj_delete(v);advance(80);
 base();m.timer_running=true;m.timer_active=true;m.timer_total_seconds=420;m.timer_seconds=252;v=rio_home_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);tap(233,74);REQUIRE(snap("smart-timer-detail"));events.clear();tap(133,257);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_ISLAND_CONTROL&&events[0].id==((4u<<16)|3));events.clear();tap(233,257);REQUIRE(events.size()==1&&events[0].id==((4u<<16)|1));m.timer_running=false;update();REQUIRE(snap("smart-timer-paused"));events.clear();tap(333,257);REQUIRE(events.size()==1&&events[0].id==((4u<<16)|2));
 base();m.watch_services.music_status=RIO_DATA_AVAILABLE;m.watch_services.music_selected_valid=true;m.watch_services.music_playing=true;m.watch_services.music_selected.id=501;m.watch_services.music_selected.duration_ms=243000;m.watch_services.music_position_ms=102000;strcpy(m.watch_services.music_selected.title,"Midnight City");strcpy(m.watch_services.music_selected.artist,"M83");update();tap(233,74);REQUIRE(snap("smart-music-detail"));events.clear();tap(233,250);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_PLAY_PAUSE);events.clear();tap(155,250);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_TRACK_PREV);events.clear();tap(310,250);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_TRACK_NEXT);REQUIRE(rio_home_island_click(v));
 base();m.fitness.state=RIO_WORKOUT_RUNNING;m.fitness.mode=RIO_WORKOUT_RUN;m.fitness.current.id=901;m.fitness.current.distance_valid=true;m.fitness.current.distance_cm=342000;m.fitness.current.active_seconds=1068;m.fitness.pace_valid=true;m.fitness.pace_sec_km=318;m.local_sensors.valid=RIO_SENSOR_HEART;m.local_sensors.heart_bpm=148;update();tap(233,74);REQUIRE(snap("smart-workout-detail"));events.clear();tap(157,280);REQUIRE(events.size()==1&&events[0].id==((20u<<16)|1));events.clear();tap(307,280);REQUIRE(events.size()==1&&events[0].id==((20u<<16)|2));
 lv_obj_delete(v);advance(80);
 base();m.approval_valid=true;m.approval.id=39;m.approval.task_id=701;m.approval.expires_in_ms=89000;strcpy(m.approval.action,"Run build?");strcpy(m.approval.scope,"build app/debug");m.task_count=1;m.tasks[0]=task(701,RIO_KIND_CODE,RIO_TASK_WAITING,0,"Build firmware","Needs approval");m.watch_services.music_status=RIO_DATA_AVAILABLE;m.watch_services.music_selected_valid=true;m.watch_services.music_playing=true;strcpy(m.watch_services.music_selected.title,"Audio");
 v=rio_home_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);REQUIRE(snap("smart-approval-priority"));tap(233,74);REQUIRE(snap("smart-approval-review"));events.clear();tap(307,271);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_APPROVAL_VIEW&&events[0].id==39);lv_obj_delete(v);advance(80);
 base();m.local_sensors.valid=RIO_SENSOR_BATTERY|RIO_SENSOR_CHARGING;m.local_sensors.battery_pct=68;m.local_sensors.charging=true;v=rio_home_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);REQUIRE(snap("smart-charging"));
 base();m.island_transfer={};m.island_transfer.valid=true;m.island_transfer.id=1;m.island_transfer.ttl_ms=30000;m.island_transfer.progress=45;strcpy(m.island_transfer.title,"report.pdf");strcpy(m.island_transfer.subtitle,"From phone · 1.2 MB");update();REQUIRE(snap("smart-transfer"));
 base();m.island_navigation.valid=true;m.island_navigation.id=1;m.island_navigation.ttl_ms=30000;m.island_navigation.distance_m=200;strcpy(m.island_navigation.instruction,"Turn left");strcpy(m.island_navigation.street,"Kexue Rd");update();REQUIRE(snap("smart-navigation"));
 base();m.civil_time_valid=true;m.utc_seconds=1798280640;m.watch_services.calendar_status=RIO_DATA_AVAILABLE;m.watch_services.calendar_count=1;m.watch_services.calendar[0].starts_at=m.utc_seconds+8*60;strcpy(m.watch_services.calendar[0].title,"Standup");update();REQUIRE(snap("smart-calendar"));
 base();m.watch_services.notifications_status=RIO_DATA_AVAILABLE;m.watch_services.notification_count=1;m.watch_services.notifications[0].id=3;strcpy(m.watch_services.notifications[0].title,"Chen · Design group");strcpy(m.watch_services.notifications[0].body,"Can you send the new watch screens before 3pm?");update();tap(233,74);REQUIRE(snap("smart-notification-expanded"));events.clear();tap(158,271);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_ISLAND_NOTIFICATION_DRAFT);
 base();m.watch_services.phone.connected=true;m.watch_services.phone.control=true;m.watch_services.phone.state=RIO_CALL_RINGING;strcpy(m.watch_services.phone.target_id,"fixture-call");m.watch_services_seq=6;update();REQUIRE(snap("smart-call-compact"));tap(233,74);REQUIRE(snap("smart-call-expanded"));events.clear();tap(307,271);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_ISLAND_ANSWER&&events[0].id==6);
 base();m.alarm_ringing=true;m.alarm_minutes=450;update();REQUIRE(snap("smart-alarm-expanded"));events.clear();tap(158,271);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_ISLAND_SNOOZE);
 lv_obj_delete(v);advance(100);base();m.page=RIO_ISLAND_SETTINGS;m.island_mask=RIO_ISLAND_DEFAULT;
 v=rio_island_settings_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(v);REQUIRE(snap("smart-settings"));events.clear();tap(370,361);REQUIRE(events.size()==1&&events[0].a==RIO_ACT_ISLAND_PREF&&events[0].id==16);
 RioDailySettings prefs{70,0,1,70,0,420,-1,0,21},decoded{};uint8_t record[RIO_DAILY_RECORD_BYTES];REQUIRE(rio_daily::prefs_encode(prefs,record,sizeof record)&&rio_daily::prefs_decode(record,sizeof record,decoded)&&decoded.island_mask==21);
 lv_obj_delete(v);advance(100);shutdown();std::cout<<"PASS native island states, expanded/fold, task identity, approval identity and scoped route, local dismiss, retry draft, real delivery actions\n";return 0;
}
