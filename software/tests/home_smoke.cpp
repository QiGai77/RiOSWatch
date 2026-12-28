#include "rio_ui.h"
#include "rio_host.h"
#include <cstdio>
#include <cstring>
#include <cassert>
#include <vector>
#include <string>
#include <filesystem>
#include <iostream>
static std::vector<RioAction> events;static uint32_t last_value=0;
static void dispatch(RioAction a,uint32_t value,void*){events.push_back(a);last_value=value;}
#define CHECK(c) do {if(!(c)){std::cerr<<"FAIL "<<#c<<std::endl;return 1;}}while(0)
int main(int argc,char**argv){
 using namespace rio_host; CHECK(init());
 std::string dir=argc>1?argv[1]:"home-preview";std::filesystem::create_directories(dir);
 RioModel m{};m.island_mask=RIO_ISLAND_DEFAULT;m.demo=true;m.online=true;std::strcpy(m.time,"10:24");
 auto* v=rio_home_create(lv_screen_active(),&m,{dispatch,nullptr});CHECK(v);
 advance(300);refresh();CHECK(snapshot(dir+"/home-idle.png"));
 tap(233,164);CHECK(events.size()==1&&events.back()==RIO_ACT_CHAT);events.clear();hold(233,164,400);CHECK(events.size()==1&&events.back()==RIO_ACT_CHAT);events.clear();hold(233,164,650);CHECK(events.size()==1&&events.back()==RIO_ACT_APPS);
 events.clear();hold(233,372,700);CHECK(events.size()==2&&events[0]==RIO_ACT_TALK_START&&events[1]==RIO_ACT_TALK_END);
 events.clear();tap(160,372);CHECK(events.size()==1&&events[0]==RIO_ACT_TASKS);
 // All 14 states render using the same Seed texture; screenshot snapshots are host demos.
 for(unsigned s=RIO_IDLE;s<=RIO_OFFLINE;s++){m.state=(RioState)s;std::strcpy(m.track,"Phone music demo");m.task_count=s==RIO_CODE?2:0;for(int i=0;i<m.task_count;i++){m.tasks[i].id=i+1;m.tasks[i].state=RIO_TASK_RUNNING;}rio_home_refresh(v,&m);advance(750);refresh();CHECK(snapshot(dir+"/state-"+std::to_string(s)+".png"));}
 m.state=RIO_LISTENING;m.speech_active=true;std::strcpy(m.transcript,"Build the firmware and tell me when it is done");rio_home_refresh(v,&m);advance(500);refresh();CHECK(snapshot(dir+"/home-listening.png"));events.clear();tap(155,374);CHECK(events.size()==1&&events[0]==RIO_ACT_STOP);m.speech_active=false;
 m.state=RIO_SPEAKING;std::strcpy(m.status,"正在回答");std::strcpy(m.transcript,"你好，正在处理任务");rio_home_refresh(v,&m);advance(330);refresh();CHECK(snapshot(dir+"/home-cjk.png"));m.status[0]=0;m.transcript[0]=0; m.state=RIO_PLAYING;rio_home_refresh(v,&m);advance(100);events.clear();tap(233,376);CHECK(events.size()==1&&events.back()==RIO_ACT_PLAYLIST);
 m.state=RIO_APPROVAL;rio_home_refresh(v,&m);advance(100);events.clear();tap(233,376);CHECK(events.size()==1&&events.back()==RIO_ACT_TASKS);
 m.state=RIO_DONE;rio_home_refresh(v,&m);advance(100);events.clear();tap(233,376);CHECK(events.size()==1&&events.back()==RIO_ACT_TASKS);
 m.state=RIO_OFFLINE;rio_home_refresh(v,&m);advance(100);
 const uint32_t shortcuts[]={RIO_APP_CLOCK,RIO_APP_TIMER,RIO_APP_LOCAL_MUSIC,RIO_APP_ALARM};
 for(int i=0;i<4;i++){events.clear();tap(158+i*50,278);CHECK(events.size()==1&&events.back()==RIO_ACT_DETAIL&&last_value==shortcuts[i]);}
 events.clear();tap(233,356);CHECK(events.size()==1&&events.back()==RIO_ACT_RECONNECT);
 lv_obj_delete(v);advance(100);refresh();shutdown();std::cout<<"PASS home 14 states, exact hold navigation, separate talk press/release, task and playlist tap, clean animation deletion\n";return 0;
}
