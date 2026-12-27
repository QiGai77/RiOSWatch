#include "rio_host.h"
#include "rio_ui.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
struct Event{RioAction action;uint32_t value;};
static std::vector<Event> events;
static void dispatch(RioAction a,uint32_t v,void*){events.push_back({a,v});}
static void require(bool ok,const char* msg){if(!ok){std::fprintf(stderr,"FAIL: %s\n",msg);std::exit(1);}}
static uint32_t enc(RioApp a,unsigned op){return (uint32_t(a)<<16)|op;}
static void tap_check(int x,int y,RioAction act,uint32_t v,const char* msg){
    events.clear();rio_host::tap(x,y);require(events.size()==1,msg);require(events[0].action==act&&events[0].value==v,msg);
}
int main(int argc,char**argv){
    const std::string out=argc>1?argv[1]:"app-smoke";
    require(rio_host::init(),"init actual lvgl platform");
    auto* root=lv_screen_active();
    RioModel m{};m.page=RIO_APPS;m.app_focus=0xff;m.demo=true;m.civil_time_valid=true;m.utc_seconds=1798280640LL;m.utc_offset_minutes=0;m.timer_seconds=300;m.alarm_minutes=420;m.volume=50;m.battery=73;
    std::strcpy(m.time,"14:23");std::strcpy(m.date,"Fri Dec 26");
    auto* view=rio_apps_create(root,&m,{dispatch,nullptr});require(view!=nullptr,"create real apps view");
    rio_host::advance(100);require(rio_host::snapshot(out+"/gallery.png"),"gallery screenshot");
    tap_check(145,165,RIO_ACT_DETAIL,RIO_APP_CLOCK,"Clock gallery navigation");
    // Each detail is rebuilt in the same view; this also tests deletion of prior LVGL child widgets.
    auto open=[&](RioApp app){m.page=RIO_APP_DETAIL;m.app=app;rio_apps_refresh(view,&m);rio_host::advance(90);};
    open(RIO_APP_CLOCK);require(rio_host::snapshot(out+"/clock.png"),"clock snapshot");
    tap_check(89,91,RIO_ACT_BACK,0,"back from clock");
    open(RIO_APP_TIMER);require(rio_host::snapshot(out+"/timer.png"),"timer screenshot");
    tap_check(280,307,RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,3),"timer add 60s");
    tap_check(185,307,RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,4),"timer minus 60s");
    tap_check(151,383,RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,1),"timer start");
    m.timer_running=true;m.timer_seconds=299;rio_apps_refresh(view,&m);rio_host::advance(80);
    require(rio_host::snapshot(out+"/timer-running.png"),"countdown screenshot");
    events.clear();rio_host::tap(280,307);require(events.empty(),"running timer increment disabled");
    m.timer_running=false;m.timer_ringing=true;rio_apps_refresh(view,&m);rio_host::advance(80);
    tap_check(151,383,RIO_ACT_APP_ACTION,enc(RIO_APP_TIMER,5),"timer dismiss");
    m.timer_ringing=false;open(RIO_APP_STOPWATCH);
    tap_check(151,377,RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,1),"stopwatch start");
    m.stopwatch_running=true;m.stopwatch_seconds=65;rio_apps_refresh(view,&m);rio_host::advance(80);
    require(rio_host::snapshot(out+"/stopwatch.png"),"stopwatch screenshot");
    tap_check(312,377,RIO_ACT_APP_ACTION,enc(RIO_APP_STOPWATCH,2),"stopwatch reset");
    open(RIO_APP_ALARM);tap_check(289,309,RIO_ACT_APP_ACTION,enc(RIO_APP_ALARM,3),"alarm plus five");
    tap_check(180,309,RIO_ACT_APP_ACTION,enc(RIO_APP_ALARM,4),"alarm minus five");
    tap_check(233,382,RIO_ACT_APP_ACTION,enc(RIO_APP_ALARM,1),"alarm enable");
    m.alarm_enabled=true;m.alarm_ringing=true;rio_apps_refresh(view,&m);rio_host::advance(80);
    require(rio_host::snapshot(out+"/alarm.png"),"alarm screenshot");
    tap_check(233,382,RIO_ACT_APP_ACTION,enc(RIO_APP_ALARM,5),"alarm dismiss");
    m.alarm_ringing=false;
    open(RIO_APP_SETTINGS);tap_check(119,325,RIO_ACT_VOLUME_DOWN,0,"volume down");tap_check(347,325,RIO_ACT_VOLUME_UP,0,"volume up");
    tap_check(233,380,RIO_ACT_APP_ACTION,enc(RIO_APP_SETTINGS,1),"mute toggle");require(rio_host::snapshot(out+"/settings.png"),"settings screenshot");
    open(RIO_APP_CALENDAR);require(rio_host::snapshot(out+"/calendar.png"),"calendar snapshot");
    open(RIO_APP_WORLD_CLOCK);require(rio_host::snapshot(out+"/world-clock.png"),"world-clock snapshot");
    open(RIO_APP_WEATHER);require(rio_host::snapshot(out+"/weather-offline.png"),"weather honest state");
    open(RIO_APP_BATTERY);m.demo=false;m.battery=255;rio_apps_refresh(view,&m);rio_host::advance(80);require(rio_host::snapshot(out+"/battery-unknown.png"),"unknown battery state");
    m.demo=true;open(RIO_APP_MUSIC);tap_check(233,325,RIO_ACT_PLAY_PAUSE,0,"music play/pause");tap_check(125,327,RIO_ACT_TRACK_PREV,0,"previous track");tap_check(342,327,RIO_ACT_TRACK_NEXT,0,"next track");require(rio_host::snapshot(out+"/music.png"),"music snapshot");
    for(auto app:{RIO_APP_NOTIFICATIONS,RIO_APP_LEVEL,RIO_APP_NOISE,RIO_APP_CAMERA,RIO_APP_ABOUT})open(app);
    m.page=RIO_APPS;m.app_focus=RIO_APP_ABOUT;rio_apps_refresh(view,&m);rio_host::advance(500);
    require(rio_host::snapshot(out+"/gallery-focus-about.png"),"focus id auto-scroll to About");
    tap_check(233,345,RIO_ACT_DETAIL,RIO_APP_ABOUT,"focus About card is actually visible/tappable");
    m.app_focus=0xff;rio_apps_refresh(view,&m);rio_host::advance(90);
    tap_check(302,421,RIO_ACT_GALLERY_FOCUS,RIO_APP_NOTIFICATIONS,"next group from first page");
    m.app_focus=RIO_APP_NOTIFICATIONS;rio_apps_refresh(view,&m);rio_host::advance(90);
    tap_check(145,165,RIO_ACT_DETAIL,RIO_APP_NOTIFICATIONS,"connected notification tile");
    tap_check(164,421,RIO_ACT_GALLERY_FOCUS,RIO_APP_CLOCK,"previous group");
    events.clear();rio_host::swipe(335,205,122,205,220);rio_host::advance(150);
    require(events.size()==1&&events[0].action==RIO_ACT_GALLERY_FOCUS&&events[0].value==RIO_APP_HEALTH,"horizontal swipe navigates group without opening tile"); 
    m.app_focus=RIO_APP_ABOUT;rio_apps_refresh(view,&m);rio_host::advance(90);
    require(rio_host::snapshot(out+"/gallery-end.png"),"final group screenshot");
    require(rio_host::flush_count()>0,"real LVGL framebuffer flush");
    lv_obj_delete(view);rio_host::advance(70);rio_host::shutdown();
    std::printf("PASS: actual LVGL app gallery, timer/stopwatch/alarm action bindings, sound/music, calendar and scroll; snapshots=%s\n",out.c_str());
}

