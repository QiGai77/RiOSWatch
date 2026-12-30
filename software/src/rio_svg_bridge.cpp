#include "rio_ui_i18n.h"
#include "rio_svg_bridge.h"
#include "rio_ui_fonts.h"
#include "rio_app.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
#include "rio_theme.h"
#include "rio_svg_live_apps.h"
#include "rio_task_island.h"
#include "rio_smart_island.h"
#include "../assets/rio_frost_assets.h"
#include "../assets/rio_seed_pose.h"
#include <cstring>
#include <cstdio>
#include <new>
#include <algorithm>
namespace rio_svg_bridge {
using namespace rio_svg_native;
static ReadAsset g_read=nullptr;static void*g_ctx=nullptr;
void configure(ReadAsset r,void*c){g_read=r;g_ctx=c;}
bool enabled(){return g_read!=nullptr;}
bool source(ReadAsset&r,void*&ctx){r=g_read;ctx=g_ctx;return r!=nullptr;}
static const RioTask* task(const RioModel&m){for(unsigned i=0;i<m.task_count;i++)if(m.tasks[i].id==m.selected_task)return &m.tasks[i];return nullptr;}
static bool has_live_activity(const RioModel&m){return (m.online&&((m.watch_services.notifications_status==RIO_DATA_AVAILABLE&&m.watch_services.unread&&(m.island_mask&RIO_ISLAND_NOTICES))||(m.watch_services.calendar_status==RIO_DATA_AVAILABLE&&m.watch_services.calendar_count)||(m.watch_services.charging.status==RIO_DATA_AVAILABLE&&m.watch_services.charging.value>.5f)))||((m.local_sensors.valid&RIO_SENSOR_CHARGING)&&m.local_sensors.charging)||m.timer_active||m.timer_running||m.timer_ringing||m.alarm_ringing||m.offline_ringing||m.playing||m.island_navigation.valid||m.island_transfer.valid||m.watch_services.phone.state==RIO_CALL_RINGING||m.watch_services.phone.state==RIO_CALL_ACTIVE||m.fitness.state!=RIO_WORKOUT_IDLE;}
unsigned select(const RioModel&m){
 if(!enabled()||rio_theme::light())return screen_count;
 if(m.page==RIO_APP_DETAIL&&m.app==RIO_APP_CALCULATOR)return find_screen("3-island-apps/19-calculator");
 unsigned live=rio_svg_live_apps::screen(m);if(live<screen_count)return live;
 if(m.page==RIO_TASKS&&!m.task_detail_open)return find_screen("1-core/13-tasks-list");
 if(m.page==RIO_TASKS&&m.task_detail_open){auto*t=task(m);if(!t||m.approval_valid)return screen_count;if(t->state==RIO_TASK_RUNNING||t->state==RIO_TASK_PAUSED)return find_screen("1-core/10-expanded-running");if(t->state==RIO_TASK_DONE)return find_screen("1-core/11-expanded-done");if(t->state==RIO_TASK_FAILED&&!t->outcome_unconfirmed)return find_screen("1-core/12-expanded-failed");}
 if(m.page!=RIO_HOME||(!m.online&&!m.demo&&m.device_profile!=RIO_PROFILE_WAVESHARE_146))return screen_count;
 if((has_live_activity(m)||m.task_count)&&m.state!=RIO_LISTENING&&m.state!=RIO_SPEAKING&&!m.conversation_active)return find_screen("1-core/09-compact-running");
 if(m.approval_valid&&m.approval.expires_in_ms)return find_screen("1-core/07-approval");

 switch(m.state){
 case RIO_OFFLINE:if(m.device_profile!=RIO_PROFILE_WAVESHARE_146)return screen_count;[[fallthrough]];
 case RIO_IDLE:return find_screen("1-core/01-home");
 case RIO_LISTENING:return find_screen("1-core/02-listening");
 case RIO_THINKING:return find_screen("1-core/03-thinking");
 case RIO_SPEAKING:return find_screen("1-core/04-speaking");
 case RIO_CODE:return find_screen("1-core/05-code");
 case RIO_SEARCH:return find_screen("1-core/14-search");
 case RIO_DOCUMENT:return find_screen("1-core/15-document");
 case RIO_COMPUTER:return find_screen("1-core/16-computer");
 case RIO_PHONE:return find_screen("1-core/17-phone");
 case RIO_DONE:return find_screen("1-core/18-done");
 default:return screen_count;
 }
}
struct Bridge{View*v=nullptr;unsigned i=screen_count;RioModel m{};RioCallbacks cb{};bool mic=false,mascot_long=false;lv_obj_t*mascot_hit=nullptr;
 rio_svg_live_apps::View* apps=nullptr;RioIsland* island=nullptr;RioSmartIsland* smart=nullptr;
 bool compact=false,task_list=false;RioIslandState island_state{};RioSmartState smart_state{};lv_obj_t* blur_seed=nullptr,*blur_controls=nullptr,*result_card=nullptr,*result_name=nullptr,*result_meta=nullptr;
};
static void send(Bridge*b,RioAction a,uint32_t v=0){if(b->cb.dispatch)b->cb.dispatch(a,v,b->cb.ctx);}
static void action(const char*a,lv_event_code_t e,void*p){
 auto*b=static_cast<Bridge*>(p);const auto&m=b->m;auto eq=[&](const char*s){return !std::strcmp(a,s);};
 if(eq("talk")){if(e==LV_EVENT_PRESSED){b->mic=true;send(b,RIO_ACT_TALK_START);}else if((e==LV_EVENT_RELEASED||e==LV_EVENT_PRESS_LOST)&&b->mic){b->mic=false;send(b,RIO_ACT_TALK_END);}return;}
 if(e!=LV_EVENT_CLICKED)return;
 if(eq("tasks"))send(b,RIO_ACT_TASKS);
 else if(eq("apps"))send(b,RIO_ACT_APPS);
 else if(eq("approval_review")&&m.approval_valid&&m.approval.expires_in_ms)send(b,RIO_ACT_APPROVAL_VIEW,m.approval.id);
 else if(eq("approval_reject")&&m.approval_valid&&m.approval.expires_in_ms)send(b,RIO_ACT_ISLAND_REJECT,m.approval.id);
 else if(eq("task_stop")){auto*t=task(m);if(t&&t->state==RIO_TASK_PAUSED&&t->can_resume&&!t->pending)send(b,RIO_ACT_CONTINUE,t->id);else if(t&&t->can_stop&&!t->pending)send(b,RIO_ACT_STOP,t->id);}
 else if(eq("task_open")){auto*t=task(m);if(t){if(t->files)send(b,RIO_ACT_FILES,t->id);else if(t->shots)send(b,RIO_ACT_SHOTS,t->id);else send(b,RIO_ACT_TASKS);}else send(b,RIO_ACT_TASKS);}
 else if(eq("task_retry")){auto*t=task(m);if(t&&t->state==RIO_TASK_FAILED&&!t->outcome_unconfirmed)send(b,RIO_ACT_TASK_RETRY_DRAFT,t->id);}
 else if(eq("task_dismiss")||eq("back"))send(b,RIO_ACT_TASKS);
 else if(eq("speech_stop"))send(b,RIO_ACT_STOP,0);
 else if(eq("keyboard"))send(b,RIO_ACT_CHAT);
 else if(eq("music"))send(b,RIO_ACT_MUSIC);
 else if(!std::strncmp(a,"calc_",5)&&m.page==RIO_APP_DETAIL&&m.app==RIO_APP_CALCULATOR){
  const char*k=a+5;unsigned n=99;if(k[0]>='0'&&k[0]<='9'&&!k[1])n=k[0]-'0';else if(!std::strcmp(k,"clear"))n=RIO_CALC_CLEAR;else if(!std::strcmp(k,"add"))n=RIO_CALC_ADD;else if(!std::strcmp(k,"sub"))n=RIO_CALC_SUB;else if(!std::strcmp(k,"mul"))n=RIO_CALC_MUL;else if(!std::strcmp(k,"div"))n=RIO_CALC_DIV;else if(!std::strcmp(k,"equals"))n=RIO_CALC_EQ;
  if(n<=RIO_CALC_CLEAR)send(b,RIO_ACT_APP_ACTION,(unsigned(RIO_APP_CALCULATOR)<<16)|n);
 }
}
static void slot(Bridge*b,const char*name,const char*t){set_text(b->v,name,t);if(!strcmp(name,"task_file")){const auto&s=screens[b->i];for(unsigned i=0;i<s.count;i++)if(s.nodes[i].slot&&!strcmp(s.nodes[i].slot,name))lv_obj_set_style_text_font(node(b->v,i),rio_ui_fonts::mono(),0);}}
static void wipe_fixture_label(Bridge*b,int y1,int y2){const auto&s=screens[b->i];for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];if(n.kind==LABEL&&n.y>=y1&&n.y<=y2&&!n.slot)lv_obj_add_flag(node(b->v,i),LV_OBJ_FLAG_HIDDEN);}}
static void align_dynamic(Bridge*b,const char*sl,const char*t,int x,int y,int w,lv_text_align_t align){
 const auto&s=screens[b->i];for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];if(n.kind==LABEL&&n.slot&&!std::strcmp(sl,n.slot)){set_text_index(b->v,i,t);auto*o=node(b->v,i);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);lv_obj_set_height(o,lv_font_get_line_height(lv_obj_get_style_text_font(o,LV_PART_MAIN))+1);lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);lv_obj_set_style_text_align(o,align,0);}}
}
static void visible(lv_obj_t*o,bool b){if(!o)return;if(b)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
static void redraw_activity(void* p){auto*b=static_cast<Bridge*>(p);if(b)refresh(b,b->m);}
static void task_tap(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));send(b,RIO_ACT_TASKS);}
static void app_tap(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));send(b,RIO_ACT_APPS);}
static void mic_tap(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));action("talk",lv_event_get_code(e),b);}
static void mascot_event(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED)b->mascot_long=false;else if(c==LV_EVENT_LONG_PRESSED){b->mascot_long=true;send(b,RIO_ACT_APPS);}else if(c==LV_EVENT_CLICKED&&!b->mascot_long)send(b,RIO_ACT_CHAT);}
static void speech_tap(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));send(b,RIO_ACT_STOP,0);}
static void keyboard_tap(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));send(b,RIO_ACT_CHAT);}
static void attach_target(lv_obj_t*o,lv_event_cb_t cb,Bridge*b,lv_event_code_t code=LV_EVENT_CLICKED){if(!o)return;lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(o,cb,code,b);}
static lv_obj_t* hit(lv_obj_t*p,int x,int y,int w,int h){auto*o=lv_obj_create(p);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_opa(o,0,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;}
static void setup_activity(Bridge*b){
 auto*v=b->v;auto*p=rio_svg_native::root(v);const auto&s=screens[b->i];
 for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];auto*o=node(v,i);if(b->task_list){visible(o,n.kind==LABEL&&n.slot&&!strcmp(n.slot,"time"));continue;}
  // Keep source mascot, icons, exact bezel. All example task rows and pill values are hidden.
  if(n.y>=49&&n.y<101&&n.w<400&&n.h<100&&n.x>=95&&n.x<375)visible(o,false);
 }
 if(b->compact){
  // Exact source bottom buttons are native. Wire real task list, mic hold and launcher.
  for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];if((n.kind==BOX||n.kind==BUTTON)&&n.y>=330&&n.y<=355&&n.w>=52&&n.w<=76){auto*o=node(v,i);if(n.x<175)attach_target(o,task_tap,b);else if(n.x<250){attach_target(o,mic_tap,b,LV_EVENT_PRESSED);attach_target(o,mic_tap,b,LV_EVENT_RELEASED);attach_target(o,mic_tap,b,LV_EVENT_PRESS_LOST);}else attach_target(o,app_tap,b);}}
  b->mascot_hit=hit(p,153,105,160,144);attach_target(b->mascot_hit,mascot_event,b,LV_EVENT_PRESSED);attach_target(b->mascot_hit,mascot_event,b,LV_EVENT_LONG_PRESSED);attach_target(b->mascot_hit,mascot_event,b);
  b->blur_seed=lv_image_create(p);lv_image_set_src(b->blur_seed,&rio_frost::seed);lv_image_set_scale(b->blur_seed,512);lv_obj_set_pos(b->blur_seed,189,133);lv_obj_remove_flag(b->blur_seed,LV_OBJ_FLAG_CLICKABLE);visible(b->blur_seed,false);
  b->blur_controls=lv_image_create(p);lv_image_set_src(b->blur_controls,&rio_frost::controls);lv_image_set_scale(b->blur_controls,512);lv_obj_set_pos(b->blur_controls,176,346);lv_obj_remove_flag(b->blur_controls,LV_OBJ_FLAG_CLICKABLE);visible(b->blur_controls,false);
 }
 b->island=rio_island_create(p,b->cb,redraw_activity,b);if(b->compact)b->smart=rio_smart_island_create(p,b->cb,redraw_activity,b);
}
static void refresh_activity(Bridge*b,const RioModel&m){
 auto&state=b->island_state;state=rio_island_refresh(b->island,&m);
 if(!b->compact)return;
 if(!(m.island_mask&RIO_ISLAND_TASKS)&&!m.approval_valid){rio_island_hide(b->island);state={};}
 b->smart_state=rio_smart_island_refresh(b->smart,&m,state.visible);if(b->smart_state.visible){rio_island_hide(b->island);state.visible=true;state.expanded=b->smart_state.expanded;}
 const auto&s=screens[b->i];bool ring=state.working&&!state.approval||state.expanded&&state.approval;
 for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];auto*o=node(b->v,i);if(n.kind==ART&&n.w>=400&&n.h>=400){visible(o,ring);lv_obj_set_style_image_opa(o,state.expanded?LV_OPA_40:LV_OPA_COVER,0);}else if(n.y>=105&&!(n.kind==LABEL&&n.slot&&!strcmp(n.slot,"time")))visible(o,!state.expanded);}
 visible(b->mascot_hit,!state.expanded);visible(b->blur_seed,state.expanded);visible(b->blur_controls,state.expanded);
 char summary[96];if(state.approval)strcpy(summary,rio_ui_i18n::caption("Waiting for you"));else if(state.active){if(rio_ui_i18n::enabled())snprintf(summary,sizeof summary,"正在处理 %u 个任务",state.active);else snprintf(summary,sizeof summary,"Working on %u task%s",state.active,state.active==1?"":"s");}else if(state.failed){if(rio_ui_i18n::enabled())snprintf(summary,sizeof summary,"%u 个任务失败",state.failed);else snprintf(summary,sizeof summary,"%u task%s failed",state.failed,state.failed==1?"":"s");}else strcpy(summary,rio_ui_i18n::caption(!m.online&&!m.demo?"Gateway offline":"Ready"));
 for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];if(n.kind==LABEL&&n.y>=260&&n.y<290){auto*o=node(b->v,i);lv_label_set_text(o,summary);lv_obj_set_style_text_font(o,rio_ui_fonts::text(26,true),0);lv_obj_set_pos(o,77,265);lv_obj_set_width(o,312);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);break;}}
}
static void destroy_bridge(lv_event_t*e){auto*b=static_cast<Bridge*>(lv_event_get_user_data(e));if(b->island)rio_island_destroy(b->island);if(b->smart)rio_smart_island_destroy(b->smart);delete b;}
Bridge* create(lv_obj_t*parent,unsigned i,const RioModel&m,RioCallbacks c){if(i>=screen_count||!g_read)return nullptr;auto*b=new(std::nothrow) Bridge;if(!b)return nullptr;b->i=i;b->cb=c;b->m=m;b->v=rio_svg_native::create(parent,i,{g_read,g_ctx,action,b,false});if(!b->v){delete b;return nullptr;}if(failed_assets(b->v)){rio_svg_native::destroy(b->v);delete b;return nullptr;}lv_obj_add_event_cb(rio_svg_native::root(b->v),destroy_bridge,LV_EVENT_DELETE,b);
 b->compact=i==find_screen("1-core/09-compact-running");b->task_list=i==find_screen("1-core/13-tasks-list");
 if(b->compact||b->task_list)setup_activity(b);
 else if(rio_svg_live_apps::screen(m)==i){b->apps=rio_svg_live_apps::create(b->v,i,m,c);if(!b->apps){rio_svg_native::destroy(b->v);return nullptr;}}
 else if(i==find_screen("1-core/01-home")){b->mascot_hit=hit(root(b),142,70,182,176);attach_target(b->mascot_hit,mascot_event,b,LV_EVENT_PRESSED);attach_target(b->mascot_hit,mascot_event,b,LV_EVENT_LONG_PRESSED);attach_target(b->mascot_hit,mascot_event,b);}
 else if(i==find_screen("1-core/05-code"))attach_target(hit(root(b),157,349,151,53),task_tap,b);
 else if(i==find_screen("1-core/04-speaking"))attach_target(hit(root(b),120,55,226,184),speech_tap,b);
 else if(i==find_screen("1-core/02-listening")){attach_target(hit(root(b),148,350,55,55),speech_tap,b);attach_target(hit(root(b),264,350,55,55),keyboard_tap,b);}
 refresh(b,m);return b;}
lv_obj_t* root(Bridge*b){return b?rio_svg_native::root(b->v):nullptr;}unsigned index(const Bridge*b){return b?b->i:screen_count;}bool held(const Bridge*b){return b&&b->mic;}
void refresh(Bridge*b,const RioModel&m){
 if(!b)return;b->m=m;align_dynamic(b,"time",m.time[0]?m.time:"--:--",165,20,136,LV_TEXT_ALIGN_CENTER);const char*id=screens[b->i].id;
 if(b->apps){rio_svg_live_apps::refresh(b->apps,m);return;}if(b->island){refresh_activity(b,m);return;}
 // The original source includes a sample “Tasks 2” and a decorative dot.
 // Derive counts from the actual model and keep the label clear of the dot.
 if(m.page==RIO_HOME){const auto&s=screens[b->i];bool taskPill=false;unsigned count=m.task_count;
  for(unsigned n=0;n<s.count;n++){const auto&nd=s.nodes[n];if(nd.kind==LABEL&&nd.semantic&&nd.y>=360&&nd.y<=375&&(!strcmp(nd.semantic,"Tasks")||!strcmp(nd.semantic,"Tasks 2"))){
   auto*o=node(b->v,n);char text[32];if(count)snprintf(text,sizeof text,"%s %u",rio_ui_i18n::caption("Tasks"),count);else snprintf(text,sizeof text,"%s",rio_ui_i18n::caption("Tasks"));lv_label_set_text(o,text);lv_obj_set_style_text_font(o,rio_ui_fonts::text(16,true),0);lv_obj_set_pos(o,count?211:218,367);lv_obj_set_width(o,92);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_LEFT,0);taskPill=true;}}
  if(taskPill)for(unsigned n=0;n<s.count;n++){const auto&nd=s.nodes[n];if(nd.kind==ART&&nd.w==9&&nd.h==9&&nd.y==371)lv_obj_set_x(node(b->v,n),count?195:202);}
 }
 if(!std::strcmp(id,"1-core/01-home")&&m.device_profile==RIO_PROFILE_WAVESHARE_146){
  const bool offline=!m.online&&!m.demo;
  const bool plan_unknown=!offline&&!std::strncmp(m.status,"Plan outcome unconfirmed",24);
  const auto&s=screens[b->i];
  for(unsigned n=0;n<s.count;n++){const auto&nd=s.nodes[n];if(nd.kind!=LABEL||!nd.semantic)continue;
   if(!std::strcmp(nd.semantic,"Ready")){lv_label_set_text(node(b->v,n),rio_ui_i18n::caption(offline?"Gateway offline":plan_unknown?"Plan unconfirmed":"Ready"));lv_obj_set_style_text_color(node(b->v,n),lv_color_hex(offline?0xA8C7FA:0xE8E7ED),0);}
   if(!std::strcmp(nd.semantic,"Hold the crown and talk to RIO"))lv_label_set_text(node(b->v,n),rio_ui_i18n::caption(offline?"Connect RIO gateway":plan_unknown?"Check Tasks or schedules":"Hold BOOT or the mic to talk"));
  }
 }

 if(!std::strcmp(id,"3-island-apps/19-calculator")){
  char expr[48]{};if(m.calc.op){const char*op=m.calc.op==RIO_CALC_ADD?"+":m.calc.op==RIO_CALC_SUB?"−":m.calc.op==RIO_CALC_MUL?"×":"÷";snprintf(expr,sizeof expr,"%.10g %s",m.calc.lhs,op);}
  align_dynamic(b,"calc_expression",expr,78,57,278,LV_TEXT_ALIGN_RIGHT);align_dynamic(b,"calc_result",m.calc.display[0]?m.calc.display:"0",78,81,278,LV_TEXT_ALIGN_RIGHT);
 }
 else if(m.page==RIO_TASKS){auto*t=task(m);if(!t)return;
  align_dynamic(b,"task_title",t->title,147,100,t->state==RIO_TASK_RUNNING||t->state==RIO_TASK_PAUSED?178:226,LV_TEXT_ALIGN_LEFT);if(t->state==RIO_TASK_DONE){char counts[60];snprintf(counts,sizeof counts,"%u files · %u screenshots",t->files,t->shots);align_dynamic(b,"task_sub",counts,147,124,224,LV_TEXT_ALIGN_LEFT);for(unsigned i=0;i<screens[b->i].count;i++){const auto&n=screens[b->i].nodes[i];if(n.kind==ART&&n.y>=145&&n.y<245&&n.w>90)visible(node(b->v,i),false);}RioAttachment f[1]{};unsigned got=rio_app_copy_task_attachments(t->id,f,1);
 if(!b->result_card){auto*o=lv_obj_create(root(b));lv_obj_remove_style_all(o);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_pos(o,122,162);lv_obj_set_size(o,222,82);lv_obj_set_style_radius(o,18,0);lv_obj_set_style_bg_color(o,lv_color_hex(0x202627),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);lv_obj_set_style_border_color(o,lv_color_hex(0x39574B),0);lv_obj_set_style_border_width(o,1,0);b->result_card=o;
 auto*icon=lv_label_create(o);lv_label_set_text(icon,LV_SYMBOL_FILE);lv_obj_set_style_text_color(icon,lv_color_hex(0x9FE6B8),0);lv_obj_set_pos(icon,12,15);
 b->result_name=lv_label_create(o);lv_obj_set_style_text_font(b->result_name,&rio_google_sans_16,0);lv_obj_set_style_text_color(b->result_name,lv_color_hex(0xE8E7ED),0);lv_obj_set_pos(b->result_name,35,14);lv_obj_set_size(b->result_name,175,23);lv_label_set_long_mode(b->result_name,LV_LABEL_LONG_DOT);
 b->result_meta=lv_label_create(o);lv_obj_set_style_text_font(b->result_meta,&rio_google_sans_14,0);lv_obj_set_style_text_color(b->result_meta,lv_color_hex(0x9A9CA6),0);lv_obj_set_pos(b->result_meta,35,44);lv_obj_set_size(b->result_meta,175,20);lv_label_set_long_mode(b->result_meta,LV_LABEL_LONG_DOT);}
 visible(b->result_card,got!=0);if(got){lv_label_set_text(b->result_name,f[0].name);char meta[64];snprintf(meta,sizeof meta,"%lu bytes · verified",(unsigned long)f[0].size_bytes);lv_label_set_text(b->result_meta,meta);}}
  else align_dynamic(b,"task_sub",t->subtitle,147,124,224,LV_TEXT_ALIGN_LEFT);slot(b,"task_file",t->subtitle);slot(b,"task_eta","");char p[24]{};if(t->progress>=0)snprintf(p,sizeof p,"%d%%",t->progress);else strcpy(p,"Live");align_dynamic(b,"task_progress",p,329,104,53,LV_TEXT_ALIGN_RIGHT);
  const auto&s=screens[b->i];for(unsigned i=0;i<s.count;i++){auto&n=s.nodes[i];if(n.action&&!strcmp(n.action,"task_stop")){auto*o=node(b->v,i);if(t->pending||(!t->can_stop&&!t->can_resume))lv_obj_add_state(o,LV_STATE_DISABLED);else lv_obj_clear_state(o,LV_STATE_DISABLED);}if(n.kind==LABEL&&n.semantic&&!strcmp(n.semantic,"Stop")&&t->state==RIO_TASK_PAUSED)set_text_index(b->v,i,rio_ui_i18n::caption("Continue"));}int completed=t->progress<0?0:t->progress*6/100;for(unsigned i=0;i<s.count;i++){const auto&n=s.nodes[i];if(n.kind==BOX&&n.h==6&&n.w==45&&n.x>=87){int part=(n.x-87)/50;lv_obj_set_style_bg_color(node(b->v,i),lv_color_hex(part<completed?0xA4DCC5:part==completed&&t->progress>=0?0xE8E7ED:0x303239),0);}}
 }else if(!std::strcmp(id,"1-core/02-listening")){
  wipe_fixture_label(b,241,295); // reference utterance is not live transcript
  // Existing app retains transcription in model; show it as genuine native label.
  for(unsigned i=0;i<screens[b->i].count;i++){const auto&n=screens[b->i].nodes[i];if(n.kind==LABEL&&n.y>=241&&n.y<=295){auto*o=node(b->v,i);lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);set_text_index(b->v,i,m.transcript[0]?m.transcript:rio_ui_i18n::caption("Listening…"));lv_obj_set_pos(o,78,247);lv_obj_set_width(o,310);lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);break;}}
 }else if(!std::strcmp(id,"1-core/05-code")){
  wipe_fixture_label(b,300,326);for(unsigned i=0;i<screens[b->i].count;i++){const auto&n=screens[b->i].nodes[i];if(n.kind==LABEL&&n.y>=300&&n.y<=326){auto*o=node(b->v,i);lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);set_text_index(b->v,i,rio_ui_i18n::caption("Working on your request"));lv_obj_set_pos(o,80,302);lv_obj_set_width(o,306);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);break;}}
 }
}
bool crown_turn(Bridge*b,int delta){if(!b)return false;if(b->apps)return rio_svg_live_apps::crown_turn(b->apps,delta);if(b->smart&&rio_smart_island_turn(b->smart,delta))return true;return false;}
bool crown_click(Bridge*b){if(!b)return false;if(b->apps)return rio_svg_live_apps::crown_click(b->apps);if(b->smart&&rio_smart_island_click(b->smart))return true;if(b->compact&&b->island_state.visible){rio_island_toggle(b->island);return true;}return false;}
}
