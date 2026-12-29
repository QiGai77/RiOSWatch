#include "rio_svg_native.h"
#include "rio_svg_bridge.h"
#include "rio_host.h"
#include "rio_local_music.h"
#include <cstdio>
#include <filesystem>
#include <string>
#include <cstring>
using namespace rio_svg_native;
static std::string action;
static unsigned hits=0;
static RioAction last_action=RIO_ACT_HOME;static uint32_t last_value=0;
static void dispatch(RioAction a,uint32_t v,void*){last_action=a;last_value=v;}
static bool read(uint32_t off,uint8_t* to,size_t len,void* ctx){auto*f=static_cast<FILE*>(ctx);return std::fseek(f,off,SEEK_SET)==0&&std::fread(to,1,len,f)==len;}
static lv_obj_t* find_label(lv_obj_t* o,const char* label){
 if(lv_obj_check_type(o,&lv_label_class)&&!std::strcmp(lv_label_get_text(o),label))return o;
 for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto*c=find_label(lv_obj_get_child(o,i),label))return c;
 return nullptr;
}
static void tapped(const char*a,lv_event_code_t e,void*){if(e==LV_EVENT_CLICKED){action=a;++hits;}}
#define CHECK(x) do{ if(!(x)){fprintf(stderr,"FAIL %s at %d\n",#x,__LINE__);return 1;} }while(0)
int main(int argc,char**argv){CHECK(argc>=3);FILE*f=std::fopen(argv[1],"rb");CHECK(f);CHECK(rio_host::init());unsigned maxmem=0,total_buttons=0,total_labels=0,total_shapes=0;
for(unsigned i=0;i<screen_count;i++){auto*v=create(lv_screen_active(),i,{read,f,tapped,nullptr,true});CHECK(v);CHECK(failed_assets(v)==0);maxmem=std::max(maxmem,decoded_bytes(v));
 std::string path=std::string(argv[2])+"/"+screens[i].id+".png";std::filesystem::create_directories(std::filesystem::path(path).parent_path());
 rio_host::advance(33);rio_host::refresh();CHECK(rio_host::snapshot(path));
 for(unsigned n=0;n<screens[i].count;n++){auto& nd=screens[i].nodes[n];if(nd.kind==BUTTON||nd.kind==HIT)++total_buttons;if(nd.kind==LABEL)++total_labels;if(nd.kind==BOX||nd.kind==GRAD)++total_shapes;}
 if(!std::strcmp(screens[i].id,"1-core/08-expanded-approval")){rio_host::tap(233,258);CHECK(action=="approval_review");CHECK(set_text(v,"approval_seconds","51s"));rio_host::advance(22);rio_host::refresh();CHECK(rio_host::snapshot(std::string(argv[2])+"/approval-live-label.png"));rio_host::tap(233,315);CHECK(action=="approval_reject");}
 destroy(v);
 if(i%10==9)printf("Rendered %u/%u\n",i+1,screen_count);
}
CHECK(screen_count==80);CHECK(hits>=2);
 // A production bridge binds the actual model, never fixture approval/task identity.
 rio_svg_bridge::configure(read,f);RioModel m{};m.online=true;m.page=RIO_HOME;m.state=RIO_APPROVAL;std::strcpy(m.time,"11:36");m.approval_valid=true;m.approval.id=42;m.approval.expires_in_ms=89000;
 unsigned id=rio_svg_bridge::select(m);CHECK(id==find_screen("1-core/07-approval"));auto*b=rio_svg_bridge::create(lv_screen_active(),id,m,{dispatch,nullptr,nullptr});CHECK(b);rio_host::advance(33);rio_host::refresh();
 rio_host::tap(233,376);CHECK(last_action==RIO_ACT_APPROVAL_VIEW&&last_value==42);lv_obj_delete(rio_svg_bridge::root(b));
 m.approval_valid=false;m.page=RIO_TASKS;m.selected_task=77;m.task_detail_open=true;m.task_count=1;m.tasks[0].id=77;m.tasks[0].state=RIO_TASK_RUNNING;m.tasks[0].progress=37;m.tasks[0].can_stop=true;std::strcpy(m.tasks[0].title,"Real job");std::strcpy(m.tasks[0].subtitle,"Compiling source");
 id=rio_svg_bridge::select(m);CHECK(id==find_screen("1-core/10-expanded-running"));b=rio_svg_bridge::create(lv_screen_active(),id,m,{dispatch,nullptr,nullptr});CHECK(b);rio_host::advance(33);rio_host::refresh();CHECK(rio_host::snapshot(std::string(argv[2])+"/task-live-model.png"));
 rio_host::tap(307,265);CHECK(last_action==RIO_ACT_STOP&&last_value==77);lv_obj_delete(rio_svg_bridge::root(b));
 // Native production bridge snapshots at the physical panel resolution.
 // Inject only test model values here; never label them live provider results.
 const struct{RioState state;const char*name;} states[]={{RIO_IDLE,"ready"},{RIO_LISTENING,"listening"},{RIO_THINKING,"thinking"},{RIO_SPEAKING,"speaking"},{RIO_CODE,"writing-code"},{RIO_SEARCH,"searching"},{RIO_DOCUMENT,"writing-documents"},{RIO_COMPUTER,"using-computer"},{RIO_PHONE,"using-phone"},{RIO_DONE,"completed"},{RIO_APPROVAL,"approval"}};
 for(auto&st:states){
  m=RioModel{};m.online=true;m.page=RIO_HOME;m.device_profile=RIO_PROFILE_WAVESHARE_146;m.state=st.state;std::strcpy(m.time,"10:24");
  if(st.state==RIO_LISTENING)std::strcpy(m.transcript,"Build the firmware and tell me when it is done");
  if(st.state==RIO_APPROVAL){m.approval_valid=true;m.approval.id=42;m.approval.expires_in_ms=89000;std::strcpy(m.approval.action,"Run build?");}
  id=rio_svg_bridge::select(m);CHECK(id<screen_count);b=rio_svg_bridge::create(lv_screen_active(),id,m,{dispatch,nullptr,nullptr});CHECK(b);rio_host::advance(50);
  CHECK(rio_host::snapshot(std::string(argv[2])+"/panel-states/"+st.name+".png",true));if(st.state==RIO_CODE){last_action=RIO_ACT_HOME;rio_host::tap(233,376);CHECK(last_action==RIO_ACT_TASKS);}lv_obj_delete(rio_svg_bridge::root(b));
 }
 // A no-crown task list must expose all tasks via physical touch. No approval
 // or task action is dispatched when merely changing pages.
 m=RioModel{};m.page=RIO_TASKS;m.online=true;m.device_profile=RIO_PROFILE_WAVESHARE_146;m.task_count=6;
 for(unsigned j=0;j<m.task_count;j++){auto&t=m.tasks[j];t.id=101+j;t.state=RIO_TASK_RUNNING;t.progress=10+j;std::snprintf(t.title,sizeof t.title,"Task %u",j+1);}
 id=rio_svg_bridge::select(m);CHECK(id==find_screen("1-core/13-tasks-list"));b=rio_svg_bridge::create(lv_screen_active(),id,m,{dispatch,nullptr,nullptr});CHECK(b);rio_host::advance(33);
 last_action=RIO_ACT_HOME;last_value=0;
 rio_host::tap(333,415);CHECK(last_action==RIO_ACT_HOME);
 CHECK(rio_host::snapshot(std::string(argv[2])+"/tasks-page-two.png",true));
 rio_host::tap(233,120);CHECK(last_action==RIO_ACT_SELECT_TASK&&last_value==105);
 lv_obj_delete(rio_svg_bridge::root(b));
 // Physical source skin must also respect shared speaker ownership, not
 // only the fallback native music view verified separately.
 static const RioLocalTrack track{"fixture.wav","Source fixture","microSD",nullptr,nullptr,0};
 CHECK(rio_local_configure(&track,1,{nullptr,[](void*,uint32_t,size_t){return true;},[](void*,const int16_t*,size_t){return true;},[](void*,bool){}}));
 rio_local_poll(true);m={};m.page=RIO_APP_DETAIL;m.app=RIO_APP_LOCAL_MUSIC;m.device_profile=RIO_PROFILE_WAVESHARE_146;
 id=rio_svg_bridge::select(m);CHECK(id==find_screen("3-island-apps/14-music-vinyl"));b=rio_svg_bridge::create(lv_screen_active(),id,m,{dispatch,nullptr,nullptr});CHECK(b);rio_host::advance(50);
 auto*play=find_label(lv_screen_active(),"Play");CHECK(find_label(lv_screen_active(),"Speaker busy")&&play&&lv_obj_has_state(lv_obj_get_parent(play),LV_STATE_DISABLED));
 last_action=RIO_ACT_HOME;rio_host::tap(233,300);CHECK(last_action==RIO_ACT_HOME);
 CHECK(rio_host::snapshot(std::string(argv[2])+"/waveshare-source-music-busy.png",true));
 rio_local_poll(false);rio_svg_bridge::refresh(b,m);rio_host::advance(50);
 play=find_label(lv_screen_active(),"Play");CHECK(play&&!lv_obj_has_state(lv_obj_get_parent(play),LV_STATE_DISABLED));
 rio_host::tap(233,300);CHECK(last_action==RIO_ACT_APP_ACTION&&last_value==((uint32_t(RIO_APP_LOCAL_MUSIC)<<16)|1));
 rio_local_shutdown();lv_obj_delete(rio_svg_bridge::root(b));rio_svg_bridge::configure(nullptr,nullptr);
 printf("PASS 80 LVGL screens; %u native labels, %u native shapes, %u button targets; largest simultaneously decoded artwork %u bytes.\n",total_labels,total_shapes,total_buttons,maxmem);
rio_host::shutdown();std::fclose(f);return 0;}
