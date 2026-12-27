#include "rio_ui.h"
#include "rio_theme.h"
#include "../assets/rio_font_cjk.h"
#include "../assets/rio_seed_pose.h"
#include <cstdio>
#include <cstring>
#include <new>
#include <initializer_list>

namespace {
constexpr int N=20;
constexpr unsigned W=218,H=215;
alignas(4) static const uint8_t seed_pixels[]={
#include "../assets/rio_seed_pixels.inc"
};
static lv_image_dsc_t seed_image(){ lv_image_dsc_t d{}; d.header.magic=LV_IMAGE_HEADER_MAGIC; d.header.cf=LV_COLOR_FORMAT_ARGB8888; d.header.w=W; d.header.h=H; d.header.stride=W*4; d.data_size=sizeof(seed_pixels);d.data=seed_pixels;return d; }
static const lv_image_dsc_t seed=seed_image();
#if LV_FONT_MONTSERRAT_28
#define FONT_LARGE (&lv_font_montserrat_28)
#else
#define FONT_LARGE LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_20
#define FONT_MEDIUM (&lv_font_montserrat_20)
#else
#define FONT_MEDIUM LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_16
#define FONT_SMALL (&lv_font_montserrat_16)
#else
#define FONT_SMALL LV_FONT_DEFAULT
#endif
// Preserve the accepted Latin typography while resolving common Chinese glyphs.
// OFL R11 CJK derivative plus LVGL built-in SC16; unsupported characters use placeholders.
static const lv_font_t* home_text_font(const lv_font_t* latin){
#if LV_FONT_SOURCE_HAN_SANS_SC_16_CJK
 static lv_font_t large=*FONT_LARGE, medium=*FONT_MEDIUM, small=*FONT_SMALL;
 large.fallback=&rio_font_cjk;medium.fallback=&rio_font_cjk;small.fallback=&rio_font_cjk;
 return latin==FONT_LARGE?&large:latin==FONT_MEDIUM?&medium:&small;
#else
 return latin;
#endif
}
static lv_color_t color(uint32_t c){return rio_theme::color(c);}
static int ri(float x){return (int)lroundf(x);}
static uint32_t blend(uint32_t a,uint32_t b,float f){uint32_t c=0;for(int i=0;i<24;i+=8)c|=(uint32_t)ri(((a>>i)&255)*(1-f)+((b>>i)&255)*f)<<i;return c;}
struct Home {
 lv_obj_t *view{},*seed_obj{},*eye[2]{},*ring[N]{},*halo[N]{},*clock{},*demo{},*status{},*caption{},*transcript{},*tasks{},*tasks_label{},*talk{},*badge{},*touch{},*dot{}; lv_obj_t* badge_lines[5]{};lv_point_precise_t badge_points[5][12]{};
 lv_point_precise_t eye_points[2][2]{};
 RioCallbacks cb{};RioModel model{};SeedMode mode=SEED_IDLE;SeedPose from{},last{};uint32_t mode_tick{},press_tick{},last_anim_tick{};bool center_pressed{},center_fired{},talk_pressed{};
};
static lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,uint32_t bg,int radius){auto* o=lv_obj_create(p);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_color(o,color(bg),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);lv_obj_set_style_radius(o,radius,0);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));return o;}
static lv_obj_t* label(lv_obj_t*p,int y,int w,const lv_font_t*f,uint32_t c){auto* o=lv_label_create(p);lv_obj_set_style_text_font(o,f,0);lv_obj_set_style_text_color(o,color(c),0);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_width(o,w);lv_obj_set_height(o,lv_font_get_line_height(f)+4);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);lv_obj_align(o,LV_ALIGN_TOP_MID,0,y);return o;}
static void show(lv_obj_t* o,bool yes){if(yes)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
static void send(Home*h,RioAction a,uint32_t value=0){if(h->cb.dispatch)h->cb.dispatch(a,value,h->cb.ctx);}
static bool music(const Home*h){return h->model.state==RIO_PLAYING;}
static bool active(const Home*h){switch(h->model.state){case RIO_THINKING:case RIO_SEARCH:case RIO_CODE:case RIO_DOCUMENT:case RIO_COMPUTER:case RIO_PHONE:case RIO_REMINDER:case RIO_PLAYING:return true;default:return false;}}
static SeedMode pose_mode(RioState s){switch(s){case RIO_LISTENING:return SEED_LISTEN;case RIO_THINKING:return SEED_THINK;case RIO_SEARCH:return SEED_SEARCH;case RIO_CODE:return SEED_CODE;case RIO_DOCUMENT:return SEED_FILES;case RIO_COMPUTER:return SEED_PC;case RIO_PHONE:return SEED_PHONE;case RIO_REMINDER:return SEED_REMINDER;case RIO_SPEAKING:return SEED_SPEAK;case RIO_PLAYING:return SEED_MUSIC;case RIO_DONE:return SEED_DONE;case RIO_APPROVAL:return SEED_APPROVAL;default:return SEED_IDLE;}}
static uint32_t accent(RioState s){switch(s){case RIO_SEARCH:return 0xA8C7FA;case RIO_CODE:return 0xA4DCC5;case RIO_DOCUMENT:return 0xD5C6F6;case RIO_COMPUTER:return 0xA8C7FA;case RIO_PHONE:return 0xBCD7FA;case RIO_REMINDER:return 0xF1CF97;case RIO_PLAYING:return 0xD4B9F8;case RIO_DONE:return 0x9FE6B8;case RIO_APPROVAL:return 0xFFD39C;case RIO_OFFLINE:return 0xF28B82;default:return 0xA8C7FA;}}
static const char* state_name(RioState s){switch(s){case RIO_IDLE:return "Ready";case RIO_LISTENING:return "Listening";case RIO_THINKING:return "Thinking";case RIO_SPEAKING:return "Speaking";case RIO_SEARCH:return "Searching";case RIO_CODE:return "Writing code";case RIO_DOCUMENT:return "Writing documents";case RIO_COMPUTER:return "Using computer";case RIO_PHONE:return "Using phone";case RIO_REMINDER:return "Setting reminder";case RIO_PLAYING:return "Listening to music";case RIO_DONE:return "Task completed";case RIO_APPROVAL:return "Needs your approval";case RIO_OFFLINE:return "Offline";default:return "Ready";}}
// Crisp, distinct monochrome glyphs on the original accent disc. Coordinates 0–46.
static void badge_path(Home*h,int row,std::initializer_list<lv_point_precise_t> points){unsigned n=0;for(auto p:points)h->badge_points[row][n++]=p;lv_line_set_points(h->badge_lines[row],h->badge_points[row],n);show(h->badge_lines[row],n>1);}
static void badge_draw(Home*h,RioState s){for(auto* o:h->badge_lines)show(o,false);switch(s){
 case RIO_SEARCH:badge_path(h,0,{{17,9},{10,14},{9,22},{14,29},{22,30},{29,25},{30,17},{25,11},{17,9}});badge_path(h,1,{{27,28},{35,36}});break;
 case RIO_CODE:badge_path(h,0,{{17,14},{7,23},{17,32}});badge_path(h,1,{{29,14},{39,23},{29,32}});badge_path(h,2,{{26,10},{20,36}});break;
 case RIO_DOCUMENT:badge_path(h,0,{{11,10},{26,10},{35,19},{35,36},{11,36},{11,10}});badge_path(h,1,{{26,10},{26,19},{35,19}});badge_path(h,2,{{16,25},{30,25}});badge_path(h,3,{{16,30},{27,30}});break;
 case RIO_COMPUTER:badge_path(h,0,{{8,12},{38,12},{38,29},{8,29},{8,12}});badge_path(h,1,{{23,29},{23,36}});badge_path(h,2,{{15,36},{31,36}});badge_path(h,3,{{20,16},{20,23},{26,21}});break;
 case RIO_PHONE:badge_path(h,0,{{15,8},{31,8},{33,10},{33,36},{31,38},{15,38},{13,36},{13,10},{15,8}});badge_path(h,1,{{20,12},{26,12}});badge_path(h,2,{{20,33},{26,33}});badge_path(h,3,{{18,19},{28,19}});badge_path(h,4,{{18,24},{25,24}});break;
 case RIO_REMINDER:badge_path(h,0,{{23,8},{13,12},{8,23},{13,34},{23,38},{33,34},{38,23},{33,12},{23,8}});badge_path(h,1,{{23,14},{23,23},{30,27}});break;
 case RIO_PLAYING:badge_path(h,0,{{18,30},{18,10},{33,15},{33,23}});badge_path(h,1,{{18,30},{15,34},{10,34},{8,31},{9,27},{14,26},{18,30}});break;
 default:badge_path(h,0,{{12,23},{13,23}});badge_path(h,1,{{22,23},{23,23}});badge_path(h,2,{{32,23},{33,23}});break;
 }}
static lv_obj_t* arc(lv_obj_t*p,int size,int width,int start,int end){auto* o=lv_arc_create(p);lv_obj_remove_style_all(o);lv_obj_set_size(o,size,size);lv_obj_center(o);lv_arc_set_rotation(o,0);lv_arc_set_bg_angles(o,start,end);lv_obj_set_style_arc_width(o,width,LV_PART_MAIN);lv_obj_set_style_arc_rounded(o,false,LV_PART_MAIN);lv_obj_set_style_arc_opa(o,LV_OPA_TRANSP,LV_PART_INDICATOR);lv_obj_remove_style(o,nullptr,LV_PART_KNOB);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));return o;}
static void animate(void* var,int32_t){auto*h=(Home*)var;auto now=lv_tick_get();if((now-h->last_anim_tick)<33)return;h->last_anim_tick=now;float t=(now-h->mode_tick)*.001f;auto p=seed_pose(h->mode,t,h->model.speech_active?.6f:0.f);if(t<.2f)p=seed_lerp(h->from,p,t/.2f);h->last=p;float fit=fminf(1.f,224.f/(H*p.sy));p.sx*=fit;p.sy*=fit;float bx=233+p.x,by=fmaxf(47+H*p.sy*.5f,fminf(271-H*p.sy*.5f,164+p.y));
 lv_image_set_scale_x(h->seed_obj,ri(p.sx*256));lv_image_set_scale_y(h->seed_obj,ri(p.sy*256));lv_obj_set_pos(h->seed_obj,ri(bx-W*.5f),ri(by-H*.5f));
 for(int i=0;i<2;i++){float ex=bx+(i?48.f:-1.f)*p.sx+p.gx,ey=by+(i?-3.f:6.f)*p.sy+p.gy+(i?1.f:-1.f)*p.tilt;float dx,dy,width;if(p.open>.34f){dx=2.55f*p.open*p.sx;dy=7*p.open*p.sy;width=11.4f*p.sx*(.82f+.18f*p.open);}else{dx=(3+2*(1-p.open))*p.sx;dy=.9f;width=(2.5f+4.8f*p.open)*p.sy;}h->eye_points[i][0]={(lv_value_precise_t)ri(ex-dx),(lv_value_precise_t)ri(ey-dy)};h->eye_points[i][1]={(lv_value_precise_t)ri(ex+dx),(lv_value_precise_t)ri(ey+dy)};lv_line_set_points(h->eye[i],h->eye_points[i],2);lv_obj_set_style_line_width(h->eye[i],ri(width),0);}
 if(active(h)){float z=now*.001f,breath=.66f+.32f*(.5f+.5f*sinf(z*1.7f));uint32_t a=accent(h->model.state);for(int j=0;j<N;j++){float ang=6.283185f*j/N,flow=.5f+.5f*cosf(ang-z*1.22f),g=.19f+.81f*flow*flow*flow;lv_obj_set_style_arc_color(h->ring[j],color(blend(a,0xE8EFFF,flow*.38f)),LV_PART_MAIN);lv_obj_set_style_arc_opa(h->ring[j],ri(255*breath*g),LV_PART_MAIN);lv_obj_set_style_arc_color(h->halo[j],color(a),LV_PART_MAIN);lv_obj_set_style_arc_opa(h->halo[j],ri(255*breath*g*.22f),LV_PART_MAIN);}lv_obj_set_y(h->badge,ri(208+2*sinf(z*3)));}
}
static void center_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED){h->press_tick=lv_tick_get();h->center_fired=false;h->center_pressed=true;}else if(c==LV_EVENT_PRESSING||c==LV_EVENT_LONG_PRESSED){if(h->center_pressed&&!h->center_fired&&lv_tick_elaps(h->press_tick)>=550){h->center_fired=true;send(h,RIO_ACT_APPS);}}else if(c==LV_EVENT_RELEASED||c==LV_EVENT_PRESS_LOST){bool held=h->center_pressed&&lv_tick_elaps(h->press_tick)>=550;bool fire=c==LV_EVENT_RELEASED&&h->center_pressed&&!h->center_fired;h->center_pressed=false;if(fire){h->center_fired=true;send(h,held?RIO_ACT_APPS:RIO_ACT_CHAT);}}}
static void task_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,music(h)?RIO_ACT_PLAYLIST:RIO_ACT_TASKS);}
static void talk_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED&&!h->talk_pressed){h->talk_pressed=true;send(h,RIO_ACT_TALK_START);}else if((c==LV_EVENT_RELEASED||c==LV_EVENT_PRESS_LOST)&&h->talk_pressed){h->talk_pressed=false;send(h,RIO_ACT_TALK_END);}}
static void cleanup(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);lv_anim_delete(h,animate);delete h;}
}
extern "C" const lv_image_dsc_t* rio_seed_image_src(void){return &seed;}
extern "C" lv_obj_t* rio_home_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks){
 auto* h=new(std::nothrow) Home;if(!h)return nullptr;h->cb=callbacks;auto* v=box(parent,0,0,RIO_W,RIO_H,0,0);h->view=v;lv_obj_set_user_data(v,h);lv_obj_add_event_cb(v,cleanup,LV_EVENT_DELETE,h);
 for(int j=0;j<N;j++){h->halo[j]=arc(v,461,12,j*18,j*18+18);h->ring[j]=arc(v,462,6,j*18,j*18+18);}
 h->clock=label(v,23,150,FONT_LARGE,0xC6C6C6);h->demo=label(v,30,68,FONT_SMALL,0x777983);lv_obj_align(h->demo,LV_ALIGN_TOP_LEFT,283,30);
 h->seed_obj=lv_image_create(v);lv_image_set_src(h->seed_obj,&seed);lv_image_set_pivot(h->seed_obj,W/2,H/2);lv_obj_remove_flag(h->seed_obj,LV_OBJ_FLAG_CLICKABLE);
 for(int i=0;i<2;i++){h->eye[i]=lv_line_create(v);lv_obj_remove_style_all(h->eye[i]);lv_obj_set_pos(h->eye[i],0,0);lv_obj_set_size(h->eye[i],RIO_W,RIO_H);lv_obj_set_style_line_color(h->eye[i],color(0x171622),0);lv_obj_set_style_line_rounded(h->eye[i],true,0);lv_obj_remove_flag(h->eye[i],LV_OBJ_FLAG_CLICKABLE);}
 h->badge=box(v,319,208,46,46,0xA8C7FA,23);for(auto &line:h->badge_lines){line=lv_line_create(h->badge);lv_obj_remove_style_all(line);lv_obj_set_pos(line,0,0);lv_obj_set_size(line,46,46);lv_obj_set_style_line_color(line,color(0x0B2036),0);lv_obj_set_style_line_width(line,3,0);lv_obj_set_style_line_rounded(line,true,0);lv_obj_remove_flag(line,LV_OBJ_FLAG_CLICKABLE);}
 h->status=label(v,291,330,home_text_font(FONT_LARGE),0xC6C6C6);h->caption=label(v,325,348,home_text_font(FONT_MEDIUM),0x8E9099);h->transcript=label(v,350,304,home_text_font(FONT_SMALL),0xE8E7ED);lv_label_set_long_mode(h->transcript,LV_LABEL_LONG_MODE_WRAP);lv_obj_set_height(h->transcript,38);
 // Tap Seed for type mode; hold Seed for Applications. Bottom pills are separate targets.
 h->touch=box(v,75,77,316,205,0,0);lv_obj_set_style_bg_opa(h->touch,LV_OPA_TRANSP,0);lv_obj_add_flag(h->touch,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->touch,center_event,LV_EVENT_ALL,h);
 h->tasks=box(v,158,394,150,52,0x2C2D32,24);lv_obj_add_flag(h->tasks,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->tasks,task_event,LV_EVENT_CLICKED,h);h->tasks_label=label(h->tasks,13,140,FONT_MEDIUM,0xE8E7ED);lv_obj_center(h->tasks_label);h->dot=box(h->tasks,17,20,8,8,0xA8C7FA,4);
 h->talk=box(v,246,394,86,52,0xA8C7FA,24);lv_obj_add_flag(h->talk,LV_OBJ_FLAG_CLICKABLE);auto* tl=label(h->talk,14,82,FONT_MEDIUM,0x0B2036);lv_label_set_text(tl,"Talk");lv_obj_center(tl);lv_obj_add_event_cb(h->talk,talk_event,LV_EVENT_ALL,h);
 h->mode_tick=lv_tick_get();if(model)rio_home_refresh(v,model);lv_anim_t a;lv_anim_init(&a);lv_anim_set_var(&a,h);lv_anim_set_exec_cb(&a,animate);lv_anim_set_values(&a,0,1000);lv_anim_set_duration(&a,1000);lv_anim_set_repeat_count(&a,LV_ANIM_REPEAT_INFINITE);lv_anim_start(&a);return v;
}
extern "C" void rio_home_refresh(lv_obj_t* view,const RioModel* model){if(!view||!model)return;auto*h=(Home*)lv_obj_get_user_data(view);if(!h)return;h->model=*model;auto m=pose_mode(model->state);if(m!=h->mode){h->from=h->last;h->mode=m;h->mode_tick=lv_tick_get();}lv_label_set_text(h->clock,model->time[0]?model->time:"--:--");show(h->demo,model->demo);lv_label_set_text(h->demo,"DEMO");const uint32_t a=accent(model->state);lv_label_set_text(h->status,model->status[0]?model->status:state_name(model->state));lv_obj_set_style_text_color(h->status,color(model->state==RIO_IDLE?0xC6C6C6:a),0);unsigned count=0;for(unsigned i=0;i<model->task_count&&i<RIO_MAX_TASKS;i++)if(model->tasks[i].state==RIO_TASK_RUNNING||model->tasks[i].state==RIO_TASK_WAITING||model->tasks[i].state==RIO_TASK_PAUSED)count++;
 char hint[80]{};const RioTask* focus=nullptr;
 for(unsigned i=0;i<model->task_count&&i<RIO_MAX_TASKS;i++){
  const auto& t=model->tasks[i];
  if(t.state==RIO_TASK_RUNNING&&(!focus||t.id==model->selected_task))focus=&t;
 }
 if(focus&&active(h)&&!music(h)&&model->state!=RIO_THINKING){
  lv_label_set_text(h->status,focus->title[0]?focus->title:state_name(model->state));
  if(focus->progress>=0&&focus->progress<=100)
   snprintf(hint,sizeof hint,count>1?"%d%% done   ·   %u active":"%d%% done",focus->progress,count);
  else snprintf(hint,sizeof hint,count>1?"%u tasks in progress":"In progress",count);
 }else if(model->state==RIO_IDLE&&!model->transcript[0])snprintf(hint,sizeof hint,"Tap: chat   Hold: apps");else if(music(h))snprintf(hint,sizeof hint,"%.63s",model->track);else if(count>1)snprintf(hint,sizeof hint,"%u tasks in progress",count);else if(active(h))snprintf(hint,sizeof hint,"Working on your request");else if(model->state==RIO_OFFLINE)snprintf(hint,sizeof hint,"Connection unavailable");else if(model->state==RIO_APPROVAL)snprintf(hint,sizeof hint,"Review in Tasks");lv_label_set_text(h->caption,hint);lv_label_set_text(h->transcript,model->transcript);show(h->transcript,model->transcript[0]&&(model->state==RIO_LISTENING||model->state==RIO_SPEAKING||model->state==RIO_DONE||model->state==RIO_IDLE));
 bool talk=model->state==RIO_IDLE||model->state==RIO_LISTENING||h->talk_pressed;show(h->talk,talk);lv_obj_set_x(h->tasks,talk?134:158);lv_obj_set_width(h->tasks,talk?100:150);lv_obj_set_width(h->tasks_label,talk?96:140);char title[24];if(music(h))snprintf(title,sizeof title,"Playlists");else if(model->approval_valid)snprintf(title,sizeof title,"Review");else if(count)snprintf(title,sizeof title,"Tasks %u",count);else snprintf(title,sizeof title,"Tasks");lv_label_set_text(h->tasks_label,title);show(h->dot,count&&!talk&&!music(h));lv_obj_set_style_bg_color(h->dot,color(a),0);show(h->badge,active(h));lv_obj_set_style_bg_color(h->badge,color(a),0);badge_draw(h,model->state);for(int j=0;j<N;j++){show(h->ring[j],active(h));show(h->halo[j],active(h));}h->last_anim_tick=lv_tick_get()-33;animate(h,0);
}







