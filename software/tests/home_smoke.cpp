#include "rio_ui.h"
#include "rio_host.h"
#include <cstdio>
#include <cstring>
#include <cassert>
#include <vector>
#include <string>
#include <filesystem>
#include <iostream>
static std::vector<RioAction> events;
static void dispatch(RioAction a,uint32_t,void*){events.push_back(a);}
#define CHECK(c) do {if(!(c)){std::cerr<<"FAIL "<<#c<<std::endl;return 1;}}while(0)
int main(int argc,char**argv){
 using namespace rio_host; CHECK(init());
 std::string dir=argc>1?argv[1]:"home-preview";std::filesystem::create_directories(dir);
 RioModel m{};m.demo=true;m.online=true;std::strcpy(m.time,"10:24");
 auto* v=rio_home_create(lv_screen_active(),&m,{dispatch,nullptr});CHECK(v);
 advance(300);refresh();CHECK(snapshot(dir+"/home-idle.png"));
 tap(233,164);CHECK(events.size()==1&&events.back()==RIO_ACT_CHAT);events.clear();hold(233,164,400);CHECK(events.size()==1&&events.back()==RIO_ACT_CHAT);events.clear();hold(233,164,650);CHECK(events.size()==1&&events.back()==RIO_ACT_APPS);
 events.clear();hold(288,430,700);CHECK(events.size()==2&&events[0]==RIO_ACT_TALK_START&&events[1]==RIO_ACT_TALK_END);
 events.clear();tap(182,430);CHECK(events.size()==1&&events[0]==RIO_ACT_TASKS);
 // All 14 states render using the same Seed texture; screenshot snapshots are host demos.
 for(unsigned s=RIO_IDLE;s<=RIO_OFFLINE;s++){m.state=(RioState)s;std::strcpy(m.track,"Phone music demo");m.task_count=s==RIO_CODE?2:0;for(int i=0;i<m.task_count;i++){m.tasks[i].id=i+1;m.tasks[i].state=RIO_TASK_RUNNING;}rio_home_refresh(v,&m);advance(750);refresh();CHECK(snapshot(dir+"/state-"+std::to_string(s)+".png"));}
 m.state=RIO_SPEAKING;std::strcpy(m.status,"正在回答");std::strcpy(m.transcript,"你好，正在处理任务");rio_home_refresh(v,&m);advance(330);refresh();CHECK(snapshot(dir+"/home-cjk.png"));m.status[0]=0;m.transcript[0]=0; m.state=RIO_PLAYING;rio_home_refresh(v,&m);advance(100);events.clear();tap(233,430);CHECK(events.size()==1&&events.back()==RIO_ACT_PLAYLIST);
 lv_obj_delete(v);advance(100);refresh();shutdown();std::cout<<"PASS home 14 states, exact hold navigation, separate talk press/release, task and playlist tap, clean animation deletion\n";return 0;
}

