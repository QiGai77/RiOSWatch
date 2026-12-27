#include "rio_host.h"
#include <cstdlib>
#include <cstdio>
#include <iostream>
#include <filesystem>
#include <vector>
#include <algorithm>
struct Event {RioAction a;uint32_t id;};
static std::vector<Event> events;
static void cb(RioAction a,uint32_t id,void*){events.push_back({a,id});}
#define REQUIRE(x) do {if(!(x)){std::cerr<<"FAIL "<<#x<<" line "<<__LINE__<<'\n';return 1;}}while(0)
static RioTask t(uint32_t id,RioTaskKind k,RioTaskState s,int p,const char* title,uint8_t shots,uint8_t files) {
 RioTask q{};q.id=id;q.kind=k;q.state=s;q.progress=p;std::snprintf(q.title,sizeof(q.title),"%s",title);std::snprintf(q.subtitle,sizeof(q.subtitle),"Actual task details");q.shots=shots;q.files=files;q.can_stop=s==RIO_TASK_RUNNING;return q;
}
int main(int argc,char** argv){
 using namespace rio_host;
 const std::filesystem::path dir=argc>1?argv[1]:"tasks-smoke";std::filesystem::create_directories(dir);
 REQUIRE(init());RioModel m{};m.demo=true;m.task_count=3;m.tasks[0]=t(101,RIO_KIND_PCB,RIO_TASK_RUNNING,68,"PCB review",2,1);
 m.tasks[1]=t(102,RIO_KIND_CODE,RIO_TASK_RUNNING,-1,"Build firmware",0,0);
 m.tasks[2]=t(103,RIO_KIND_PDF,RIO_TASK_DONE,100,"Course report",0,1);
 auto* o=rio_tasks_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(o!=nullptr);advance(250);refresh();
 REQUIRE(snapshot((dir/"tasks-list.png").string()));REQUIRE(framebuffer()[390*RIO_W+108]==0);std::vector<uint16_t> before(framebuffer(),framebuffer()+framebuffer_pixels());
 advance(700);refresh();REQUIRE(!std::equal(before.begin(),before.end(),framebuffer()));
 // Press first row, reorder before release; must not dispatch the new task.
 set_pointer(233,180,true);advance(100);std::swap(m.tasks[0],m.tasks[1]);rio_tasks_refresh(o,&m);advance(100);set_pointer(233,180,false);advance(100);REQUIRE(events.empty());
 std::swap(m.tasks[0],m.tasks[1]);rio_tasks_refresh(o,&m);advance(120);
 tap(233,180);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==101);
 REQUIRE(snapshot((dir/"tasks-detail.png").string()));tap(123,314);REQUIRE(events.back().a==RIO_ACT_SHOTS&&events.back().id==101);
 tap(199,314);REQUIRE(events.back().a==RIO_ACT_FILES&&events.back().id==101);
 tap(233,390);REQUIRE(events.back().a==RIO_ACT_STOP&&events.back().id==101);
 tap(233,90);REQUIRE(events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==0);
 tap(309,398);REQUIRE(snapshot((dir/"tasks-page2.png").string()));
 tap(233,180);REQUIRE(events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==103);
 REQUIRE(snapshot((dir/"tasks-complete.png").string()));auto count=events.size();tap(123,314);REQUIRE(events.size()==count);tap(199,314);REQUIRE(events.back().a==RIO_ACT_FILES&&events.back().id==103);
  // Crown rotates to an ID on a different page while collapsed: select and highlight, never open detail.
 tap(233,90);tap(157,398);tap(233,90);
 m.selected_task=103;m.task_detail_open=false;rio_tasks_refresh(o,&m);advance(120);refresh();
 REQUIRE(snapshot((dir/"tasks-crown-focus.png").string()));REQUIRE(framebuffer()[132*RIO_W+233]!=0);
 count=events.size();tap(199,314);REQUIRE(events.size()==count); // not an attachment view
 tap(233,180);REQUIRE(events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==103);
 // Crown confirm (same ID, open flag true) opens details, now with an actual CJK fixture.
 m.task_detail_open=true;std::snprintf(m.tasks[2].title,sizeof(m.tasks[2].title),"%s","课程报告");
 std::snprintf(m.tasks[2].subtitle,sizeof(m.tasks[2].subtitle),"%s","已完成课程报告");rio_tasks_refresh(o,&m);advance(120);refresh();
 REQUIRE(snapshot((dir/"tasks-crown-confirm-cjk.png").string()));tap(199,314);REQUIRE(events.back().a==RIO_ACT_FILES&&events.back().id==103);
 // A reorder while crown focus visible retains that ID, not the former row index.
 m.task_detail_open=false;rio_tasks_refresh(o,&m);advance(70);std::swap(m.tasks[0],m.tasks[2]);rio_tasks_refresh(o,&m);advance(70);
 tap(233,180);REQUIRE(events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==103);
 m.task_count=0;m.selected_task=0;m.task_detail_open=false;rio_tasks_refresh(o,&m);advance(80);REQUIRE(snapshot((dir/"tasks-empty.png").string()));
 lv_obj_delete(o);advance(100);
 // Static card presses produce immediate native framebuffer feedback; release
 // outside the hit area returns the surface to rest without selecting a task.
 events.clear();m={};m.demo=true;m.service_epoch=1;m.task_count=1;
 m.tasks[0]=t(201,RIO_KIND_PDF,RIO_TASK_DONE,100,"Pressure fixture",0,1);
 o=rio_tasks_create(lv_screen_active(),&m,{cb,nullptr});REQUIRE(o);advance(250);refresh();
 const size_t sample=225*RIO_W+300;const auto resting=framebuffer()[sample];
 set_pointer(233,180,true);advance(90);refresh();REQUIRE(framebuffer()[sample]!=resting);
 REQUIRE(snapshot((dir/"task-pressed.png").string()));
 set_pointer(233,50,true);advance(120);set_pointer(233,50,false);advance(500);refresh();
 REQUIRE(events.empty()&&framebuffer()[sample]==resting);
 // A new approval appearing during a collapse press is not the intended action.
 set_pointer(233,90,true);advance(70);m.approval_valid=true;m.approval.id=12;rio_tasks_refresh(o,&m);advance(80);
 set_pointer(233,90,false);advance(100);REQUIRE(events.empty());
 tap(233,90);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_APPROVAL_VIEW&&events.back().id==12);
 // Same header, different approval ID before release must be ignored.
 events.clear();set_pointer(233,90,true);advance(70);m.approval.id=13;rio_tasks_refresh(o,&m);advance(80);
 set_pointer(233,90,false);advance(100);REQUIRE(events.empty());
 // Stop targets are captured at press, not re-read after an external selection.
 m.approval_valid=false;m.task_count=2;m.tasks[0]=t(301,RIO_KIND_CODE,RIO_TASK_RUNNING,25,"A",0,1);
 m.tasks[1]=t(302,RIO_KIND_CODE,RIO_TASK_RUNNING,40,"B",0,1);m.selected_task=301;m.task_detail_open=true;
 rio_tasks_refresh(o,&m);advance(100);set_pointer(233,390,true);advance(80);
 m.selected_task=302;rio_tasks_refresh(o,&m);advance(80);set_pointer(233,390,false);advance(100);REQUIRE(events.empty());
 tap(233,390);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_STOP&&events.back().id==302);
 // A permission disallowed then restored before release is still a new intent.
 events.clear();set_pointer(233,390,true);advance(80);
 m.tasks[1].pending=2;rio_tasks_refresh(o,&m);advance(70);m.tasks[1].pending=0;rio_tasks_refresh(o,&m);advance(70);
 set_pointer(233,390,false);advance(100);REQUIRE(events.empty());
 // A reused stable ID after reconnect cannot inherit an old row press.
 m.task_detail_open=false;m.selected_task=301;rio_tasks_refresh(o,&m);advance(100);
 set_pointer(233,180,true);advance(80);++m.service_epoch;rio_tasks_refresh(o,&m);advance(80);
 set_pointer(233,180,false);advance(100);REQUIRE(events.empty());
 tap(233,180);REQUIRE(events.size()==1&&events.back().a==RIO_ACT_SELECT_TASK&&events.back().id==301);
 lv_obj_delete(o);advance(200);shutdown();
 std::cout<<"PASS native LVGL task flow: animated pixels, stable-ID reorder, page, select, attachments, stop, terminal, crown focus/confirm/reorder, removal, timer cleanup, visual press/release, proposal and stop identity, reconnect cancellation\n";return 0;
}


