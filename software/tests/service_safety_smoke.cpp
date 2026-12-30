#include "rio_host.h"
#include "rio_app.h"
#include "rio_chat_text.h"
#include "rio_approval_review.h"
#include "rio_svg_bridge.h"
#include "../src/app/rio_preview_pixels.h"
#include <cstdlib>
#include <iostream>
#include <vector>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <algorithm>
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL "<<#x<<" line "<<__LINE__<<'\n';return 1;}}while(0)
struct Call {RioAction action;uint32_t id,request;};
static std::vector<Call> calls;
static std::vector<std::string> profile_requests;
static void hook(RioAction action,uint32_t id,void*){calls.push_back({action,id,rio_app_pending_request_id(id)});if(action==RIO_ACT_CHAT_SEND&&id==1)profile_requests.emplace_back(rio_app_model()->chat_outgoing);}
static void tick(uint32_t ms){rio_app_tick(ms);}
static void action(RioAction a,uint32_t id=0,uint32_t ms=30){rio_app_dispatch(a,id,nullptr);rio_host::advance(ms,tick);}
static RioTask make(uint32_t id,const char* title,RioTaskState state=RIO_TASK_RUNNING){
 RioTask t{};t.id=id;t.kind=RIO_KIND_CODE;t.state=state;t.progress=state==RIO_TASK_RUNNING?42:0;t.can_stop=true;t.can_resume=state==RIO_TASK_PAUSED;t.shots=4;t.files=1;std::snprintf(t.title,sizeof t.title,"%s",title);return t;
}
static RioApproval proposal(uint32_t id,uint32_t task_id,uint32_t ttl=15000){
 RioApproval a{};a.id=id;a.task_id=task_id;a.expires_in_ms=ttl;std::snprintf(a.action,sizeof a.action,"Read test report");std::snprintf(a.scope,sizeof a.scope,"Fixture /tmp/rio-scope/report.txt");return a;
}
static const RioTask* task(uint32_t id){auto*m=rio_app_model();for(unsigned i=0;i<m->task_count;++i)if(m->tasks[i].id==id)return &m->tasks[i];return nullptr;}
static lv_obj_t* find_label(lv_obj_t* node,const char* text){
 if(lv_obj_check_type(node,&lv_label_class)&&!std::strcmp(lv_label_get_text(node),text))return node;
 for(unsigned i=0;i<lv_obj_get_child_count(node);++i)if(auto* x=find_label(lv_obj_get_child(node,i),text))return x;
 return nullptr;
}
static lv_obj_t* find_keyboard(lv_obj_t* node){
 if(lv_obj_check_type(node,&lv_keyboard_class))return node;
 for(unsigned i=0;i<lv_obj_get_child_count(node);++i)if(auto* x=find_keyboard(lv_obj_get_child(node,i)))return x;
 return nullptr;
}
static bool keyboard_key(lv_obj_t* kb,const char* key){
 const char* const* map=lv_keyboard_get_map_array(kb);unsigned n=0;
 for(;*map&&**map;++map){if(!std::strcmp(*map,"\n"))continue;
  if(!std::strcmp(*map,key)){lv_buttonmatrix_set_selected_button(kb,n);return lv_obj_send_event(kb,LV_EVENT_VALUE_CHANGED,nullptr)==LV_RESULT_OK;}++n;}
 return false;
}
static unsigned preview_allocs=0,preview_frees=0;
static bool preview_allocation_fails=false;
static void* fixture_preview_alloc(std::size_t n){
 ++preview_allocs;
 return preview_allocation_fails?nullptr:std::malloc(n);
}
static void fixture_preview_free(void* p){++preview_frees;std::free(p);}
int main(int argc,char**argv){
 using namespace rio_host;auto dir=std::filesystem::path(argc>1?argv[1]:"service-smoke");std::filesystem::create_directories(dir);
 // The preview owner has no resident 50 KiB array and does not allocate
 // until a valid frame is accepted. Failed allocation can be retried without
 // losing capacity, and clearing the frame wipes bytes while retaining the
 // same address until LVGL has replaced its old image object.
 {
  using rio_app_detail::PreviewPixels;
  static_assert(sizeof(PreviewPixels)<=2*sizeof(void*),"preview must not reserve an internal RAM frame");
  PreviewPixels pixels;
  std::vector<uint8_t> source(PreviewPixels::capacity,0x6a);
  CHECK(!pixels.data()&&preview_allocs==0);
  CHECK(!pixels.copy(source.data(),source.size()+1,fixture_preview_alloc,fixture_preview_free)&&preview_allocs==0);
  preview_allocation_fails=true;
  CHECK(!pixels.copy(source.data(),source.size(),fixture_preview_alloc,fixture_preview_free)&&!pixels.data());
  CHECK(preview_allocs==1&&preview_frees==0);
  preview_allocation_fails=false;
  CHECK(pixels.copy(source.data(),source.size(),fixture_preview_alloc,fixture_preview_free));
  const auto* stable=pixels.data();
  CHECK(stable&&std::memcmp(stable,source.data(),source.size())==0);
  pixels.clear();
  CHECK(pixels.data()==stable&&std::all_of(stable,stable+source.size(),[](uint8_t x){return x==0;}));
  CHECK(pixels.copy(source.data(),2,fixture_preview_alloc,fixture_preview_free));
  CHECK(pixels.data()==stable&&preview_allocs==2&&stable[0]==0x6a&&stable[1]==0x6a&&stable[2]==0&&stable[source.size()-1]==0);
 }
 CHECK(preview_frees==1);
 // Pure review gate isolates render eligibility from session identity checks.
 rio_review::Gate review;review.layout(false,true);
 CHECK(review.decide(RIO_ACT_APPROVE,false)==rio_review::Decision::Ignore);
 CHECK(review.open_scope()&&review.full_scope()&&!review.open_scope());
 CHECK(review.decide(RIO_ACT_APPROVE,false)==rio_review::Decision::Ignore);
 review.layout(true,false);CHECK(review.decide(RIO_ACT_APPROVE,true)==rio_review::Decision::RenderConfirmation);
 CHECK(review.armed()&&review.decide(RIO_ACT_APPROVE_CONFIRM,true)==rio_review::Decision::Ignore);
 review.layout(true,false);CHECK(review.decide(RIO_ACT_APPROVE_CONFIRM,true)==rio_review::Decision::Submit);
 review.reset();CHECK(!review.full_scope()&&!review.armed()&&review.decide(RIO_ACT_REJECT,true)==rio_review::Decision::Submit);
 CHECK(init());rio_app_init(false);CHECK(!rio_app_model()->online);
 RioTask ts[]={make(10,"Fixture task A"),make(11,"Fixture task B",RIO_TASK_PAUSED)};
 rio_app_set_service(hook,nullptr,true);CHECK(!rio_app_model()->online);
 CHECK(!rio_app_replace_tasks(ts,2));CHECK(!rio_app_set_service_session(hook,nullptr,true,0));
 CHECK(rio_app_set_service_session(hook,nullptr,true,1));CHECK(rio_app_model()->online&&rio_app_model()->service_epoch==1);
 CHECK(!rio_app_replace_tasks_scoped(2,1,ts,2));CHECK(rio_app_replace_tasks_scoped(1,1,ts,2));CHECK(!rio_app_replace_tasks_scoped(1,1,ts,2));CHECK(!rio_app_replace_tasks(ts,2));
 action(RIO_ACT_TASKS);action(RIO_ACT_SELECT_TASK,10);CHECK(rio_app_model()->selected_task==10);
 // Queue crown selection, then physical minus captures old ID. New focus cannot be stopped.
 rio_app_input_crown_turn(1);rio_app_input_minus();advance(50,tick);CHECK(calls.empty()&&rio_app_model()->selected_task==11);
 action(RIO_ACT_STOP,0);CHECK(calls.empty()); // zero means speech ONLY
 CHECK(rio_app_set_conversation_active(1,true));uint32_t turn=rio_app_conversation_id();CHECK(turn);
 CHECK(rio_app_conversation_feedback(1,turn,RIO_THINKING,"Fixture thinking","",false));CHECK(!rio_app_model()->speech_active);
 rio_app_input_minus();advance(40,tick);CHECK(calls.size()==1&&calls.back().action==RIO_ACT_STOP&&calls.back().id==0&&!rio_app_model()->conversation_active);
 CHECK(!rio_app_conversation_feedback(1,turn,RIO_SPEAKING,"Late", "Late",true));CHECK(!rio_app_end_conversation_scoped(1,turn));CHECK(!rio_app_feedback_scoped(1,RIO_SPEAKING,"Late","Late",true));calls.clear();
 // Non-demo stop remains RUNNING until actual snapshot; duplicate/invalid receipt rejected.
 action(RIO_ACT_SELECT_TASK,10);action(RIO_ACT_STOP,10);CHECK(calls.size()==1&&calls.back().id==10&&calls.back().request);uint32_t request=calls.back().request;
 CHECK(task(10)->state==RIO_TASK_RUNNING&&task(10)->pending==2);snapshot((dir/"pending-stop.png").string());
 action(RIO_ACT_STOP,10);CHECK(calls.size()==1);CHECK(!rio_app_task_action_result(2,10,request,true));CHECK(!rio_app_task_action_result(1,11,request,true));CHECK(!rio_app_task_action_result(1,10,request+1,true));
 CHECK(!rio_app_task_action_unconfirmed(2,10,request)&&!rio_app_task_action_unconfirmed(1,10,request+1));
 CHECK(rio_app_task_action_unconfirmed(1,10,request));CHECK(!rio_app_task_action_result(1,10,request,true));CHECK(task(10)->state==RIO_TASK_RUNNING&&task(10)->pending==2);
 CHECK(!std::strcmp(rio_app_model()->status,"Task outcome unconfirmed; check state"));
 CHECK(rio_app_replace_tasks_scoped(1,2,ts,2));CHECK(task(10)->pending==2);
 ts[0].state=RIO_TASK_CANCELLED;ts[0].can_stop=false;CHECK(rio_app_replace_tasks_scoped(1,3,ts,2));CHECK(task(10)->pending==0&&task(10)->state==RIO_TASK_CANCELLED);calls.clear();
 // Paused task stop cannot be considered complete just because it remains PAUSED.
 action(RIO_ACT_SELECT_TASK,11);action(RIO_ACT_STOP,11);CHECK(task(11)->pending==2);request=calls.back().request;
 CHECK(rio_app_task_action_result(1,11,request,false));CHECK(task(11)->state==RIO_TASK_PAUSED&&task(11)->pending==0);
 action(RIO_ACT_CONTINUE,11);CHECK(task(11)->pending==1);request=calls.back().request;CHECK(rio_app_task_action_result(1,11,request,true));
 CHECK(rio_app_replace_tasks_scoped(1,4,ts,2));CHECK(task(11)->pending==1);
 ts[1].state=RIO_TASK_RUNNING;ts[1].can_resume=false;CHECK(rio_app_replace_tasks_scoped(1,5,ts,2));CHECK(task(11)->pending==0);calls.clear();
 // Source-skin mode runs the same adversarial review/expiry tests at new touch targets.
 FILE* assets=argc>2?std::fopen(argv[2],"rb"):nullptr;CHECK(argc<=2||assets);
 if(assets)rio_svg_bridge::configure([](uint32_t o,uint8_t*d,size_t n,void*c){auto*f=static_cast<FILE*>(c);return std::fseek(f,o,SEEK_SET)==0&&std::fread(d,1,n,f)==n;},assets);
 auto touch_approve=[&](){if(assets)tap(233,find_label(lv_screen_active(),"Exact scope")?330:258,tick);else tap(313,373,tick);};
 auto touch_reject=[&](){if(assets)tap(233,316,tick);else tap(153,373,tick);};
 // Structured approval: no implicit approval, wrong id, expired, stale/replay.
 auto p=proposal(1,11);CHECK(!rio_app_set_approval_scoped(2,&p));CHECK(rio_app_set_approval_scoped(1,&p));advance(30,tick);
 CHECK(rio_app_model()->page==RIO_APPROVAL_DETAIL&&rio_app_model()->approval_valid);
 CHECK(snapshot((dir/"approval-review.png").string()));rio_app_input_plus();rio_app_input_minus();advance(20,tick);CHECK(calls.empty());
 // A queued task-header review carries the exact proposal ID. A stale review
 // cannot retarget whatever approval happens to be current after Unlock.
 action(RIO_ACT_BACK);CHECK(rio_app_model()->page==RIO_TASKS&&rio_app_model()->approval_valid);
 action(RIO_ACT_APPROVAL_VIEW,2);CHECK(rio_app_model()->page==RIO_TASKS&&calls.empty());
 action(RIO_ACT_APPROVAL_VIEW,1);CHECK(rio_app_model()->page==RIO_APPROVAL_DETAIL&&calls.empty());
 action(RIO_ACT_APPROVE,2);CHECK(calls.empty());CHECK(!rio_app_approval_result(1,1,true));
 touch_approve();CHECK(calls.size()==1&&calls.back().action==RIO_ACT_APPROVE&&calls.back().id==1&&rio_app_model()->approval_decision_pending);
 action(RIO_ACT_APPROVE,1);CHECK(calls.size()==1);CHECK(!rio_app_approval_result(2,1,true));CHECK(rio_app_approval_result(1,1,true));CHECK(!rio_app_model()->approval_valid);CHECK(!rio_app_set_approval_scoped(1,&p));calls.clear();
 p=proposal(2,11,10);CHECK(rio_app_set_approval_scoped(1,&p));rio_app_dispatch(RIO_ACT_APPROVE,2,nullptr);advance(20,tick);CHECK(calls.empty()&&!rio_app_model()->approval_valid);
 p=proposal(3,11);p.scope[0]='\n';CHECK(!rio_app_set_approval_scoped(1,&p));p=proposal(3,11);CHECK(rio_app_set_approval_scoped(1,&p));advance(30,tick);touch_reject();CHECK(calls.size()==1&&calls.back().action==RIO_ACT_REJECT&&calls.back().id==3);CHECK(rio_app_approval_result(1,3,true));calls.clear();
 p=proposal(4,11);std::snprintf(p.scope,sizeof p.scope,"%s","Fixture 😀");CHECK(rio_app_set_approval_scoped(1,&p));advance(30,tick);action(RIO_ACT_APPROVE,4);CHECK(calls.empty());action(RIO_ACT_REJECT,4);CHECK(calls.size()==1&&calls.back().action==RIO_ACT_REJECT);CHECK(rio_app_approval_result(1,4,true));calls.clear();
 // Two sequential hashes must emphasize the reviewed file, not just the operation.
 p=proposal(5,11);p.agent_step=1;std::snprintf(p.action,sizeof p.action,"hash");std::snprintf(p.scope,sizeof p.scope,"Gateway inbox: first.txt; SHA-256");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,5);
 CHECK(find_label(lv_screen_active(),"Verify first.txt")&&find_label(lv_screen_active(),p.scope));CHECK(snapshot((dir/"approval-first.png").string()));
 action(RIO_ACT_APPROVE,5);CHECK(calls.size()==1&&calls.back().id==5);CHECK(rio_app_approval_result(1,5,true));calls.clear();
 p=proposal(6,11);p.agent_step=2;std::snprintf(p.action,sizeof p.action,"hash");std::snprintf(p.scope,sizeof p.scope,"Gateway inbox: second.txt; SHA-256");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,6);
 CHECK(find_label(lv_screen_active(),"Verify second.txt")&&find_label(lv_screen_active(),p.scope));CHECK(snapshot((dir/"approval-second.png").string()));
 action(RIO_ACT_APPROVE,5);CHECK(calls.empty());action(RIO_ACT_APPROVE,6);CHECK(calls.size()==1&&calls.back().id==6);CHECK(rio_app_approval_result(1,6,true));calls.clear();
 p=proposal(7,11);std::snprintf(p.scope,sizeof p.scope,"Workspace: /home/rioprojects/engineering/Alpha-alpha-v2/final_report/review/approved/final.txt");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,7);
 CHECK(find_label(lv_screen_active(),"Full scope")&&!find_label(lv_screen_active(),p.scope));
 action(RIO_ACT_APPROVE,7);CHECK(calls.empty());
 action(RIO_ACT_APPROVAL_SCOPE,6);CHECK(!find_label(lv_screen_active(),p.scope));
 rio_app_dispatch(RIO_ACT_APPROVAL_SCOPE,7,nullptr);rio_app_dispatch(RIO_ACT_APPROVE,7,nullptr);advance(30,tick);CHECK(calls.empty());
 CHECK(find_label(lv_screen_active(),p.scope));CHECK(snapshot((dir/"approval-long-scope.png").string()));
 // Leaving and re-opening resets the reviewed page, including a same-tick back/reopen.
 rio_app_dispatch(RIO_ACT_BACK,0,nullptr);rio_app_dispatch(RIO_ACT_APPROVAL_VIEW,7,nullptr);
 rio_app_dispatch(RIO_ACT_APPROVE,7,nullptr);advance(30,tick);CHECK(calls.empty()&&find_label(lv_screen_active(),"Full scope"));
 touch_approve();CHECK(calls.empty()&&find_label(lv_screen_active(),p.scope));
 action(RIO_ACT_APPROVE,7);CHECK(calls.size()==1&&calls.back().id==7);CHECK(rio_app_approval_result(1,7,true));calls.clear();
 // Risky remote input requires a distinct confirmation action, not repeated approval.
 p=proposal(8,11);std::snprintf(p.action,sizeof p.action,"windows.client_click");std::snprintf(p.scope,sizeof p.scope,"Configured visible foreground window; click x=200,y=150");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,8);action(RIO_ACT_APPROVE_CONFIRM,8);CHECK(calls.empty());
 action(RIO_ACT_APPROVE,8);CHECK(calls.empty()&&!rio_app_model()->approval_decision_pending);CHECK(snapshot((dir/"approval-confirm.png").string()));
 action(RIO_ACT_APPROVE,8);CHECK(calls.empty());action(RIO_ACT_BACK);action(RIO_ACT_APPROVAL_VIEW,8);action(RIO_ACT_APPROVE_CONFIRM,8);CHECK(calls.empty());
 touch_approve();CHECK(calls.empty());touch_approve();CHECK(calls.size()==1&&calls.back().action==RIO_ACT_APPROVE&&calls.back().id==8);CHECK(rio_app_approval_result(1,8,true));calls.clear();
 // Build review retains exact terminal scope while making the profile prominent.
 p=proposal(9,0);std::snprintf(p.action,sizeof p.action,"build.project");std::snprintf(p.scope,sizeof p.scope,"Build firmware ninja -C /workspace/rios/firmware/build");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,9);
 CHECK(find_label(lv_screen_active(),"Build firmware")&&find_label(lv_screen_active(),"Action: build.project")&&find_label(lv_screen_active(),p.scope));CHECK(snapshot((dir/"approval-build.png").string()));
 action(RIO_ACT_APPROVE,9);CHECK(calls.size()==1&&calls.back().action==RIO_ACT_APPROVE&&calls.back().id==9);CHECK(rio_app_approval_result(1,9,true));calls.clear();
 // A long remote-input proposal needs both the scope page and a separately rendered confirmation.
 p=proposal(10,11);std::snprintf(p.action,sizeof p.action,"android.app_tap");
 std::snprintf(p.scope,sizeof p.scope,"Authorized Android app; package com.example.documentviewer; tap x=200,y=150 foreground only");
 CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,10);CHECK(find_label(lv_screen_active(),"Full scope"));
 action(RIO_ACT_APPROVE_CONFIRM,10);CHECK(calls.empty());
 touch_approve();CHECK(find_label(lv_screen_active(),p.scope)&&calls.empty());
 rio_app_dispatch(RIO_ACT_APPROVE,10,nullptr);rio_app_dispatch(RIO_ACT_APPROVE_CONFIRM,10,nullptr);advance(30,tick);
 CHECK(calls.empty()&&find_label(lv_screen_active(),"Confirm"));
 touch_approve();CHECK(calls.size()==1&&calls.back().action==RIO_ACT_APPROVE&&calls.back().id==10);
 CHECK(rio_app_approval_result(1,10,true));calls.clear();
 if(assets){p=proposal(11,11);std::snprintf(p.action,sizeof p.action,"mcp.call");std::snprintf(p.scope,sizeof p.scope,"Tool: fixture.read; resource local report");CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,11);CHECK(find_label(lv_screen_active(),p.scope));CHECK(snapshot((dir/"approval-mcp.png").string()));tap(233,320,tick);CHECK(calls.size()==1&&calls.back().action==RIO_ACT_REJECT&&calls.back().id==11);CHECK(rio_app_approval_result(1,11,true));calls.clear();}
 // A newer authenticated snapshot may revoke a proposal while its decision
 // is still in flight (e.g. approved/rejected elsewhere). Never retain a
 // stale Waiting-for-gateway card or suppress the replacement proposal.
 p=proposal(12,11);CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,12);
 touch_approve();CHECK(calls.size()==1&&calls.back().id==12&&rio_app_model()->approval_decision_pending);
 CHECK(!rio_app_revoke_approval_scoped(2,12)&&!rio_app_revoke_approval_scoped(1,13));
 CHECK(rio_app_revoke_approval_scoped(1,12));advance(30,tick);
 CHECK(!rio_app_model()->approval_valid&&!rio_app_model()->approval_decision_pending&&rio_app_model()->online);
 CHECK(!std::strcmp(rio_app_model()->status,"Proposal closed; decision unconfirmed"));
 CHECK(!rio_app_approval_result(1,12,true));CHECK(!rio_app_set_approval_scoped(1,&p));
 p=proposal(13,11);CHECK(rio_app_set_approval_scoped(1,&p));action(RIO_ACT_APPROVAL_VIEW,13);
 CHECK(rio_app_model()->approval_valid&&rio_app_model()->approval.id==13&&!rio_app_model()->approval_decision_pending);
 CHECK(!rio_app_approval_result(1,12,true)&&calls.size()==1);
 CHECK(rio_app_revoke_approval_scoped(1,13));calls.clear();
 if(assets){rio_svg_bridge::configure(nullptr,nullptr);std::fclose(assets);}
 // Real metadata: 4 image entries and one file entry, explicit current task/id only.
 RioAttachment entries[5]{};for(unsigned i=0;i<5;++i){entries[i].id=100+i;entries[i].task_id=11;entries[i].is_image=i<4;entries[i].size_bytes=12800;std::snprintf(entries[i].name,sizeof entries[i].name,"fixture-%u.%s",i,i<4?"png":"pdf");std::snprintf(entries[i].mime,sizeof entries[i].mime,"%s",i<4?"image/png":"application/pdf");}
 CHECK(!rio_app_set_attachments_scoped(2,1,entries,5));CHECK(rio_app_set_attachments_scoped(1,1,entries,5));CHECK(!rio_app_set_attachments_scoped(1,1,entries,5));
 action(RIO_ACT_TASKS);action(RIO_ACT_SELECT_TASK,11);action(RIO_ACT_SHOTS,11);CHECK(rio_app_model()->page==RIO_ATTACHMENTS&&calls.back().action==RIO_ACT_SHOTS&&calls.back().id==11);
 CHECK(snapshot((dir/"attachment-list.png").string()));tap(327,318,tick);CHECK(snapshot((dir/"attachment-page2.png").string()));
 tap(139,170,tick);CHECK(calls.back().action==RIO_ACT_OPEN_ATTACHMENT&&calls.back().id==103);
 // A lost legacy preview response must reach a recoverable error,
 // rather than leaving "Waiting for authorized image" forever.
 const auto expired_preview=rio_app_preview_request_id();CHECK(expired_preview);
 rio_app_tick(41000);advance(30,tick);
 CHECK(find_label(lv_screen_active(),"Preview unavailable")&&find_label(lv_screen_active(),"Retry"));
 tap(233,305,tick);const auto preview_nonce=rio_app_preview_request_id();CHECK(preview_nonce&&preview_nonce!=expired_preview);
 CHECK(!rio_app_preview_failed(1,11,103,expired_preview));
 std::vector<uint16_t> rgb(80*80,0xF800);auto*bytes=reinterpret_cast<const uint8_t*>(rgb.data());uint32_t size=uint32_t(rgb.size()*2);
 CHECK(!rio_app_set_preview_rgb565(2,11,103,preview_nonce,80,80,bytes,size));CHECK(!rio_app_set_preview_rgb565(1,10,103,preview_nonce,80,80,bytes,size));CHECK(!rio_app_set_preview_rgb565(1,11,100,preview_nonce,80,80,bytes,size));CHECK(!rio_app_set_preview_rgb565(1,11,103,preview_nonce,161,1,bytes,size));CHECK(!rio_app_set_preview_rgb565(1,11,103,preview_nonce,80,80,bytes,size-1));
 CHECK(!rio_app_set_preview_rgb565(1,11,103,expired_preview,80,80,bytes,size));
 CHECK(rio_app_set_preview_rgb565(1,11,103,preview_nonce,80,80,bytes,size));advance(80,tick);refresh();CHECK(framebuffer()[245*RIO_W+233]==0xF800);CHECK(snapshot((dir/"actual-rgb565-preview.png").string()));
 // On removal clear preview/content/pending, reappearance allowed only same identity.
 CHECK(rio_app_replace_tasks_scoped(1,6,ts,1));advance(30,tick);CHECK(!rio_app_set_preview_rgb565(1,11,103,preview_nonce,80,80,bytes,size));
 CHECK(rio_app_replace_tasks_scoped(1,7,ts,2));action(RIO_ACT_TASKS);action(RIO_ACT_SELECT_TASK,11);action(RIO_ACT_SHOTS,11);size_t n=calls.size();action(RIO_ACT_OPEN_ATTACHMENT,103);CHECK(calls.size()==n);
 // Disconnect clears approvals, sensitive state and queued commands. Stale feedback cannot restore.
 action(RIO_ACT_BACK);action(RIO_ACT_SELECT_TASK,11);rio_app_dispatch(RIO_ACT_STOP,11,nullptr);
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,1));CHECK(!rio_app_model()->online&&rio_app_model()->task_count==0&&!rio_app_model()->approval_valid);
 CHECK(!rio_app_feedback_scoped(1,RIO_SPEAKING,"stale","stale",true));CHECK(!rio_app_model()->speech_active&&rio_app_model()->transcript[0]==0);
 CHECK(!rio_app_set_service_session(hook,nullptr,true,1));CHECK(rio_app_set_service_session(hook,nullptr,true,2));CHECK(rio_app_replace_tasks_scoped(2,1,ts,2));advance(80,tick);CHECK(calls.size()==n);CHECK(!rio_app_set_attachments_scoped(1,2,entries,5));
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,2));advance(50,tick);CHECK(!rio_app_model()->online&&rio_app_model()->task_count==0);
 // Authenticated chat privacy, exact UTF-8 outgoing text, explicit reply
 // truncation, native Chinese Pinyin candidate selection, live task cards,
 // and long-lived task identity cache.
 CHECK(rio_app_set_service_session(hook,nullptr,true,3));
 action(RIO_ACT_CHAT);CHECK(rio_app_model()->page==RIO_TYPE);
 const std::string message=std::string(254,'x')+"中y";
 rio_app_set_chat_draft(message.c_str());CHECK(rio_app_chat_send());
 CHECK(rio_app_model()->chat_count==2&&message==rio_app_model()->chat_outgoing);
 CHECK(std::string(rio_app_model()->chat[0].text)+rio_app_model()->chat[1].text==message);
 uint32_t text_turn=0;CHECK(rio_app_chat_started_scoped(3,&text_turn));
 auto reply=std::string(254,'a')+"中Answer";
 CHECK(rio_app_chat_reply_scoped(3,text_turn,true,reply.c_str(),"DeepSeek"));
 const auto* model=rio_app_model();CHECK(model->chat_count==3&&!model->chat_busy&&!model->chat_outgoing[0]);
 CHECK(std::string(model->chat[2].text)==std::string(252,'a')+"...");
 char invalid[]={char(0xe4),char(0xb8),0};rio_app_set_chat_draft(invalid);CHECK(!rio_app_chat_send());
 rio_app_set_chat_draft((std::string(511,'a')+"中").c_str());CHECK(!rio_app_chat_send());
 CHECK(std::strlen(rio_app_model()->chat_draft)==511);
 rio_app_set_chat_draft("");advance(60,tick);
 // Actual LVGL keyboard callbacks, candidate buttons and rendered glyphs.
 rio_app_input_crown_click();advance(40,tick);
 auto* toggle=find_label(lv_screen_active(),"EN");CHECK(toggle);
 CHECK(lv_obj_send_event(lv_obj_get_parent(toggle),LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);
 auto* kb=find_keyboard(lv_screen_active());CHECK(kb);
 tap(270,396,tick);tap(309,323,tick); // real touch coordinates for N and I
 auto* ni=find_label(lv_screen_active(),"你");CHECK(ni);
 CHECK(lv_obj_send_event(lv_obj_get_parent(ni),LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);
 CHECK(keyboard_key(kb,"h")&&keyboard_key(kb,"a")&&keyboard_key(kb,"o"));
 refresh();CHECK(snapshot((dir/"pinyin-candidates.png").string()));
 auto* hao=find_label(lv_screen_active(),"好");CHECK(hao);
 CHECK(lv_obj_send_event(lv_obj_get_parent(hao),LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);
 advance(60,tick);CHECK(std::string(rio_app_model()->chat_draft)=="你好");
 CHECK(snapshot((dir/"pinyin-input.png").string()));
 CHECK(keyboard_key(kb,"n")); // uncommitted composition must not cross epochs.
 CHECK(rio_app_set_service_session(hook,nullptr,true,4));
 advance(60,tick);model=rio_app_model();
 CHECK(!model->chat_count&&!model->chat_draft[0]&&!model->chat_outgoing[0]&&!model->chat_busy);
 CHECK(!rio_app_chat_reply_scoped(3,text_turn,true,"Old secret","Old"));
 // Same task ID but changed contents must update the visible chat card.
 RioTask t=make(1,"Task before");std::snprintf(t.subtitle,sizeof t.subtitle,"Reading");
 CHECK(rio_app_replace_tasks_scoped(4,1,&t,1));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"Task before")&&find_label(lv_screen_active(),"Reading"));
 std::snprintf(t.subtitle,sizeof t.subtitle,"Writing");t.state=RIO_TASK_DONE;
 CHECK(rio_app_replace_tasks_scoped(4,2,&t,1));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"Writing")&&find_label(lv_screen_active(),"COMPLETE"));
 // An unresolved remote execution is not a verified failure, and suggesting
 // retry may duplicate a real side effect. Legacy gateway wire uses failed
 // state plus an explicit unconfirmed subtitle.
 t.state=RIO_TASK_FAILED;t.can_stop=t.can_resume=false;t.shots=t.files=0;
 std::snprintf(t.subtitle,sizeof t.subtitle,"Gateway closed; outcome unconfirmed");
 CHECK(rio_app_replace_tasks_scoped(4,3,&t,1));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"UNCONFIRMED")&&!find_label(lv_screen_active(),"FAILED"));
 action(RIO_ACT_TASK_RETRY_DRAFT,1);CHECK(!rio_app_model()->chat_draft[0]);
 action(RIO_ACT_TASKS);action(RIO_ACT_SELECT_TASK,1);
 CHECK(find_label(lv_screen_active(),"Outcome unconfirmed")&&!find_label(lv_screen_active(),"Retry…"));
 // Explicit new flag also works for a non-legacy subtitle; reject invalid
 // control flags and suppress direct retry even without a visible button.
 t.outcome_unconfirmed=true;t.can_stop=true;std::snprintf(t.subtitle,sizeof t.subtitle,"Verify remote receipt");
 CHECK(!rio_app_replace_tasks_scoped(4,4,&t,1));t.can_stop=false;
 CHECK(rio_app_replace_tasks_scoped(4,4,&t,1));advance(60,tick);
 CHECK(rio_app_model()->tasks[0].outcome_unconfirmed);
 action(RIO_ACT_TASK_RETRY_DRAFT,1);CHECK(rio_app_model()->page==RIO_TASKS&&!rio_app_model()->chat_draft[0]);
 t.outcome_unconfirmed=false;t.state=RIO_TASK_DONE;std::snprintf(t.subtitle,sizeof t.subtitle,"Writing");
 // Bounded authenticated snapshots continue after the 128th task ID.
 for(uint32_t id=2;id<=200;++id){t.id=id;CHECK(rio_app_replace_tasks_scoped(4,id+3,&t,1));}
 CHECK(rio_app_model()->tasks[0].id==200);
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,4));
 // Owner-opted-in generic cue survives a known transport loss, not a sign-out.
 const int64_t due_base=1798280640;const char* cue_key="0123456789abcdef0123456789abcdef";
 CHECK(rio_app_set_utc_time(due_base,0));CHECK(rio_app_set_service_session(hook,nullptr,true,5));
 RioWatchServices ws{};ws.music_volume=255;ws.music_position_ms=-1;ws.notifications_status=RIO_DATA_AVAILABLE;
 ws.notification_count=1;ws.unread=1;ws.notifications[0].id=7;strcpy(ws.notifications[0].title,"Private live title");
 ws.offline_cues.available=true;ws.offline_cues.issued_at=due_base;ws.offline_cues.valid_until=due_base+600;ws.offline_cues.count=1;
 strcpy(ws.offline_cues.items[0].key,cue_key);ws.offline_cues.items[0].due_at=due_base+2;
 CHECK(rio_app_set_watch_services_scoped(5,1,&ws));
 CHECK(rio_app_model()->offline_cue_count==1);
 CHECK(rio_app_set_service_session_transport(nullptr,nullptr,false,5));action(RIO_ACT_HOME);
 CHECK(!rio_app_model()->online&&!rio_app_model()->watch_services.notification_count&&rio_app_model()->offline_cue_count==1);
 rio_app_tick(1000);CHECK(!rio_app_model()->offline_ringing);
 rio_app_tick(1000);advance(30,tick);
 CHECK(rio_app_model()->offline_ringing&&find_label(lv_screen_active(),"Offline reminder")&&!find_label(lv_screen_active(),"Private live title"));
 CHECK(snapshot((dir/"offline-cue.png").string()));tap(233,315,tick);CHECK(!rio_app_model()->offline_ringing);
 CHECK(rio_app_set_service_session_transport(hook,nullptr,true,6));
 // The first recovered Watch snapshot can have no usable offline plan.
 // It must not forget the previously delivered generic cue's key before its
 // corresponding live notification reappears.
 ws.offline_cues={};ws.notification_count=0;ws.unread=0;
 CHECK(rio_app_set_watch_services_scoped(6,1,&ws));advance(30,tick);
 ws.notification_count=1;ws.unread=1;strcpy(ws.notifications[0].offline_key,cue_key);
 CHECK(rio_app_set_watch_services_scoped(6,2,&ws));advance(30,tick);
 CHECK(rio_app_model()->watch_services.unread==1&&!rio_app_model()->offline_ringing&&!find_label(lv_screen_active(),"New notification"));
 // Explicit sign-out must remove the local plan, distinct from a transport loss.
 ws.offline_cues.available=true;ws.offline_cues.issued_at=due_base;ws.offline_cues.valid_until=due_base+600;
 ws.offline_cues.count=1;strcpy(ws.offline_cues.items[0].key,"abcdef0123456789abcdef0123456789");ws.offline_cues.items[0].due_at=due_base+5;
 CHECK(rio_app_set_watch_services_scoped(6,3,&ws)&&rio_app_model()->offline_cue_count==1);
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,6));
 rio_app_tick(4000);advance(30,tick);CHECK(!rio_app_model()->offline_ringing&&!rio_app_model()->offline_cue_count);
 // An old profile save may finish after the user edits onboarding again.
 // It confirms only the exact earlier preferences, never the unsent edit.
 CHECK(rio_app_set_service_session(hook,nullptr,true,7));
 action(RIO_ACT_OPEN_ONBOARDING);profile_requests.clear();
 action(RIO_ACT_ONBOARDING_PREF,0);CHECK(profile_requests.size()==1&&rio_app_model()->profile_pending_sync);
 uint32_t old_turn=0;CHECK(rio_app_chat_started_scoped(7,&old_turn));
 const std::string old_profile=profile_requests[0];
 action(RIO_ACT_ONBOARDING_PREF,(1u<<8)|(1u<<6)); // new voice and tone while old response in flight
 CHECK(rio_app_model()->ui_voice==1&&rio_app_model()->ui_tone==1&&profile_requests.size()==1);
 CHECK(rio_app_chat_reply_scoped(7,old_turn,true,old_profile.c_str(),"RIO"));
 CHECK(rio_app_model()->profile_pending_sync);advance(60,tick);
 CHECK(profile_requests.size()==2&&profile_requests[1]!=old_profile&&profile_requests[1].find("\nDirect\ntide")!=std::string::npos);
 uint32_t new_turn=0;CHECK(rio_app_chat_started_scoped(7,&new_turn));
 CHECK(!rio_app_chat_reply_scoped(7,old_turn,true,old_profile.c_str(),"RIO"));
 CHECK(rio_app_chat_reply_scoped(7,new_turn,true,profile_requests[1].c_str(),"RIO"));
 CHECK(!rio_app_model()->profile_pending_sync);advance(60,tick);CHECK(profile_requests.size()==2);
 // A malformed/mismatching echo without a newer edit must not claim saved
 // or cause a tight auto-resend. A deliberate sync may safely retry it.
 action(RIO_ACT_ONBOARDING_PREF,(2u<<6));CHECK(profile_requests.size()==3);
 uint32_t wrong_turn=0;CHECK(rio_app_chat_started_scoped(7,&wrong_turn));
 CHECK(rio_app_chat_reply_scoped(7,wrong_turn,true,old_profile.c_str(),"RIO"));
 CHECK(rio_app_model()->profile_pending_sync&&!std::strcmp(rio_app_model()->chat_status,"Profile confirmation mismatch"));advance(80,tick);CHECK(profile_requests.size()==3);
 action(RIO_ACT_PROFILE_SYNC);CHECK(profile_requests.size()==4);
 uint32_t retry_turn=0;CHECK(rio_app_chat_started_scoped(7,&retry_turn));
 CHECK(rio_app_chat_reply_scoped(7,retry_turn,true,profile_requests[3].c_str(),"RIO"));CHECK(!rio_app_model()->profile_pending_sync);
 // Quiet-hour draft must not snap back to stale gateway values at Save.
 RioWatchServices quiet{};quiet.music_volume=255;quiet.music_position_ms=-1;
 quiet.agent.available=true;quiet.agent.quiet_available=true;quiet.agent.quiet_start=1320;quiet.agent.quiet_end=420;
 CHECK(rio_app_set_watch_services_scoped(7,1,&quiet));action(RIO_ACT_AGENT_SETTINGS);
 tap(233,353,tick);tap(233,184,tick);CHECK(find_label(lv_screen_active(),"Quiet hours · Off"));
 tap(233,145,tick);CHECK(find_label(lv_screen_active(),"Quiet hours · On"));
 tap(233,270,tick);CHECK(rio_app_model()->profile_busy&&find_label(lv_screen_active(),"Quiet hours · On"));
 uint32_t quiet_turn=0;CHECK(rio_app_chat_started_scoped(7,&quiet_turn));
 tap(150,218,tick);CHECK(find_label(lv_screen_active(),"22:30 – 07:00"));
 CHECK(rio_app_chat_reply_scoped(7,quiet_turn,true,"action\nquiet","RIO"));
 quiet.agent.quiet_enabled=true;CHECK(rio_app_set_watch_services_scoped(7,2,&quiet));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"22:30 – 07:00")); // old ack cannot erase later edit
 tap(233,270,tick);CHECK(rio_app_chat_started_scoped(7,&quiet_turn));
 CHECK(rio_app_chat_reply_scoped(7,quiet_turn,false,"","Failed"));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"22:30 – 07:00")); // failed save retains draft
 tap(233,270,tick);CHECK(rio_app_chat_started_scoped(7,&quiet_turn));
 CHECK(rio_app_chat_reply_scoped(7,quiet_turn,true,"action\nquiet","RIO"));
 quiet.agent.quiet_start=1350;CHECK(rio_app_set_watch_services_scoped(7,3,&quiet));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"22:30 – 07:00"));
 quiet.agent.quiet_enabled=false;CHECK(rio_app_set_watch_services_scoped(7,4,&quiet));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"Quiet hours · Off")); // now confirmed, follow gateway
 // Saving a reminder is a create, not an idempotent UI toggle. A confirmed
 // unchanged form must return to its list instead of inviting a second Save
 // with a different request ID and creating a duplicate reminder.
 quiet.automations={true,1,0,0,120};CHECK(rio_app_set_watch_services_scoped(7,5,&quiet));advance(30,tick);
 action(RIO_ACT_BACK);tap(150,353,tick);tap(233,360,tick);CHECK(find_label(lv_screen_active(),"New reminder"));
 tap(300,372,tick);CHECK(rio_app_model()->profile_busy);
 uint32_t schedule_turn=0;CHECK(rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,true,"action\ndaily_reminder","RIO"));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"Scheduled")&&!find_label(lv_screen_active(),"Save daily"));
 // A newer edit in flight should remain on the form, not be discarded.
 tap(233,360,tick);CHECK(find_label(lv_screen_active(),"New reminder"));
 tap(300,372,tick);CHECK(rio_app_chat_started_scoped(7,&schedule_turn));
 tap(360,188,tick);CHECK(rio_app_chat_reply_scoped(7,schedule_turn,true,"action\ndaily_reminder","RIO"));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"New reminder")&&find_label(lv_screen_active(),"Save daily"));
 tap(300,372,tick);CHECK(rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,false,"","Failed"));advance(60,tick);
 CHECK(find_label(lv_screen_active(),"New reminder")&&find_label(lv_screen_active(),"Save daily"));
 CHECK(!std::strcmp(rio_app_model()->chat_status,"Save unconfirmed; retry same"));
 const char* reminder="action\ndaily_reminder\n600\n0\nDaily reminder\nconfirm";
 CHECK(rio_app_profile(reminder));const auto stable=rio_app_model()->profile_action_request_id;CHECK(stable&&rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,false,"","Lost response"));
 CHECK(rio_app_profile("action\nweekly_reminder\n600\n0\nStudy reminder\n3\nconfirm"));const auto other=rio_app_model()->profile_action_request_id;CHECK(other&&other!=stable&&rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,true,"action\ndaily_reminder","RIO")); // mismatched ack not success
 CHECK(!std::strcmp(rio_app_model()->chat_status,"Save unconfirmed; retry same"));
 CHECK(rio_app_profile(reminder)&&rio_app_model()->profile_action_request_id==stable&&rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,true,"action\ndaily_reminder","RIO"));
 CHECK(rio_app_profile(reminder)&&rio_app_model()->profile_action_request_id!=stable&&rio_app_chat_started_scoped(7,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(7,schedule_turn,true,"action\ndaily_reminder","RIO"));
 // A 412 owner watch can have a different offset from stored gateway quiet
 // hours. Render local times and never submit a guessed UTC offset at boot.
 rio_app_init_profile(false,RIO_PROFILE_WAVESHARE_146);CHECK(rio_app_set_service_session(hook,nullptr,true,1));CHECK(rio_app_set_utc_time(1798280640,480));
 RioWatchServices zoned{};zoned.music_volume=255;zoned.music_position_ms=-1;zoned.agent.available=true;zoned.agent.quiet_available=true;zoned.agent.quiet_enabled=true;zoned.agent.quiet_start=1320;zoned.agent.quiet_end=420;zoned.agent.quiet_offset=0;zoned.automations={true,0,0,0,120};
 CHECK(rio_app_set_watch_services_scoped(1,1,&zoned));action(RIO_ACT_AGENT_SETTINGS);tap(233,353,tick);tap(233,184,tick);
 CHECK(find_label(lv_screen_active(),"06:00 – 15:00"));
 auto count=profile_requests.size();rio_app_set_clock(nullptr,nullptr);advance(60,tick);tap(233,270,tick);
 CHECK(profile_requests.size()==count&&!rio_app_model()->profile_busy&&find_label(lv_screen_active(),"Clock unavailable"));
 CHECK(rio_app_set_utc_time(1798280640,480));advance(60,tick);CHECK(find_label(lv_screen_active(),"06:00 – 15:00"));
 tap(150,218,tick);tap(233,270,tick);CHECK(profile_requests.back()=="action\nquiet\n1\n390\n900\n480\nconfirm");uint32_t zone_turn=0;CHECK(rio_app_chat_started_scoped(1,&zone_turn));
 CHECK(rio_app_chat_reply_scoped(1,zone_turn,true,"action\nquiet","RIO"));zoned.agent.quiet_start=390;zoned.agent.quiet_end=900;
 CHECK(rio_app_set_watch_services_scoped(1,2,&zoned));advance(60,tick);CHECK(find_label(lv_screen_active(),"06:30 – 15:00")); // mismatched offset must not acknowledge
 zoned.agent.quiet_offset=480;CHECK(rio_app_set_watch_services_scoped(1,3,&zoned));advance(60,tick);
 zoned.agent.quiet_start=400;CHECK(rio_app_set_watch_services_scoped(1,4,&zoned));advance(60,tick);CHECK(find_label(lv_screen_active(),"06:40 – 15:00"));
 action(RIO_ACT_APPS);action(RIO_ACT_DETAIL,27);tap(233,360,tick);CHECK(find_label(lv_screen_active(),"New reminder"));
 count=profile_requests.size();rio_app_set_clock(nullptr,nullptr);advance(60,tick);tap(300,372,tick);CHECK(profile_requests.size()==count&&!rio_app_model()->profile_busy&&find_label(lv_screen_active(),"Clock unavailable"));
 CHECK(rio_app_set_utc_time(1798280640,480));advance(60,tick);tap(300,372,tick);CHECK(profile_requests.size()==count+1&&profile_requests.back().find("\n480\nDaily reminder\n")!=std::string::npos);
 CHECK(rio_app_chat_started_scoped(1,&zone_turn));CHECK(rio_app_chat_reply_scoped(1,zone_turn,true,"action\ndaily_reminder","RIO"));advance(60,tick);
 // A lost decision receipt cannot retire an authenticated pending proposal
 // or silently authorize a repeat. Risky approval needs its second review again.
 action(RIO_ACT_TASKS);auto retry_proposal=proposal(1,0);std::strcpy(retry_proposal.action,"windows.client_click");std::strcpy(retry_proposal.scope,"Visible window x=200,y=150");
 CHECK(rio_app_set_approval_scoped(1,&retry_proposal));advance(30,tick);auto old_calls=calls.size();
 action(RIO_ACT_APPROVE,1);action(RIO_ACT_APPROVE_CONFIRM,1);CHECK(calls.size()==old_calls+1&&rio_app_model()->approval_decision_pending);
 auto expiry=rio_app_model()->approval.expires_in_ms;CHECK(rio_app_approval_result(1,1,false));advance(30,tick);
 CHECK(rio_app_model()->approval_valid&&!rio_app_model()->approval_decision_pending&&rio_app_model()->approval.expires_in_ms<=expiry&&calls.size()==old_calls+1);
 action(RIO_ACT_APPROVE_CONFIRM,1);CHECK(calls.size()==old_calls+1);action(RIO_ACT_APPROVE,1);action(RIO_ACT_APPROVE_CONFIRM,1);CHECK(calls.size()==old_calls+2&&rio_app_model()->approval_decision_pending);
 CHECK(rio_app_revoke_approval_scoped(1,1)&&!rio_app_model()->approval_valid);CHECK(!rio_app_approval_result(1,1,true));
 // Disconnected transport may retry only the exact action under its
 // original identity; hard scope changes must discard that identity.
 CHECK(rio_app_profile(reminder));const auto reconnect_id=rio_app_model()->profile_action_request_id;
 CHECK(reconnect_id&&rio_app_model()->profile_action_origin_epoch==1&&rio_app_chat_started_scoped(1,&schedule_turn));
 CHECK(rio_app_chat_reply_scoped(1,schedule_turn,false,"","Lost response"));
 CHECK(rio_app_set_service_session_transport(nullptr,nullptr,false,1));
 CHECK(rio_app_set_service_session_transport(hook,nullptr,true,2));
 CHECK(rio_app_profile(reminder)&&rio_app_model()->profile_action_request_id==reconnect_id&&rio_app_model()->profile_action_origin_epoch==1);
 CHECK(rio_app_chat_started_scoped(2,&schedule_turn)&&!rio_app_chat_reply_scoped(1,schedule_turn,true,"action\ndaily_reminder","RIO"));
 CHECK(rio_app_chat_reply_scoped(2,schedule_turn,true,"action\ndaily_reminder","RIO"));
 CHECK(rio_app_profile(reminder)&&rio_app_model()->profile_action_request_id!=reconnect_id&&rio_app_model()->profile_action_origin_epoch==2);
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,2));
 CHECK(rio_app_set_service_session(hook,nullptr,true,3));
 CHECK(rio_app_profile(reminder)&&rio_app_model()->profile_action_origin_epoch==3);
 std::cout<<"PASS scoped service isolation, captured IDs, pending receipts, exact approval/reject/expiry/replay, attachment pagination, real RGB565 payload, disconnect and reappearance\n";shutdown();return 0;
}
