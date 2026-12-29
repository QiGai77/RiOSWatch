#include "rio_ui.h"
#include "rio_chat_text.h"
#include "rio_ui_fonts.h"
#include "rio_ui_i18n.h"
#include "rio_svg_native.h"
#if __has_include("src/misc/cache/instance/lv_image_cache.h")
#include "src/misc/cache/instance/lv_image_cache.h"
#else
#include "misc/cache/instance/lv_image_cache.h"
#endif
#include "rio_theme.h"
#include "rio_task_island.h"
#include "rio_smart_island.h"
#include "rio_local_music.h"
#include "../assets/rio_island_icons.h"
#include "../assets/rio_frost_assets.h"
#include "../assets/rio_font_cjk.h"
#include "../assets/rio_seed_pose.h"
#include "../assets/rio_halo_colors.h"
#include "../assets/rio_halo_ring_data.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#include "../assets/rio_halo_icons.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_halo_cjk_26)
LV_FONT_DECLARE(rio_halo_cjk_14)
#include <cstdio>
#include <cstring>
#include <new>
#include <initializer_list>

namespace {
constexpr int N=60;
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
 static lv_font_t large=*rio_ui_fonts::text(26,true), medium=*rio_ui_fonts::text(20), small=*rio_ui_fonts::text(16), bold26=rio_google_sans_bold_26, regular14=rio_google_sans_14, regular16=rio_google_sans_16, regular20=rio_google_sans_20, cjk26=rio_halo_cjk_26, cjk14=rio_halo_cjk_14;
 large.fallback=&rio_font_cjk;medium.fallback=&rio_font_cjk;small.fallback=&rio_font_cjk;cjk26.fallback=&rio_font_cjk;cjk14.fallback=&rio_font_cjk;bold26.fallback=&cjk26;regular14.fallback=&cjk14;regular16.fallback=&rio_font_cjk;regular20.fallback=&rio_font_cjk;
 return latin==&rio_google_sans_bold_26?&bold26:latin==&rio_google_sans_14?&regular14:latin==&rio_google_sans_16?&regular16:latin==&rio_google_sans_20?&regular20:latin==FONT_LARGE?&large:latin==FONT_MEDIUM?&medium:&small;
#else
 return latin;
#endif
}
static lv_color_t color(uint32_t c){return rio_theme::color(c);}
static int ri(float x){return (int)lroundf(x);}
static uint32_t blend(uint32_t a,uint32_t b,float f){uint32_t c=0;for(int i=0;i<24;i+=8)c|=(uint32_t)ri(((a>>i)&255)*(1-f)+((b>>i)&255)*f)<<i;return c;}
struct Home {
 lv_obj_t *view{},*seed_obj{},*eye[2]{},*ring[N]{},*offline_ring[12]{},*clock{},*demo{},*status{},*caption{},*transcript{},*tasks{},*tasks_label{},*talk{},*badge{},*touch{},*dot{}; lv_obj_t* badge_lines[5]{}; lv_obj_t* badge_img{},*offline_apps[4]{},*wave[11]{},*voice_cancel{},*voice_keyboard{},*reconnect_icon{}; uint32_t last_halo_tick{}; lv_obj_t* smooth_halo{}; lv_image_dsc_t halo_image{}; uint16_t* halo_pixels{}; const rio_halo::RingData* loaded_ring{};RioIsland* island{};RioIslandState island_state{};RioSmartIsland* smart{};RioSmartState smart_state{};lv_obj_t* island_controls[3]{},*frost_seed{},*frost_controls{};lv_point_precise_t badge_points[5][12]{};
 lv_point_precise_t eye_points[2][2]{};
 RioCallbacks cb{};RioModel model{};SeedMode mode=SEED_IDLE;SeedPose from{},last{};uint32_t mode_tick{},press_tick{},last_anim_tick{};bool center_pressed{},center_fired{},talk_pressed{};
};
static lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,uint32_t bg,int radius){auto* o=lv_obj_create(p);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_color(o,color(bg),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);lv_obj_set_style_radius(o,radius,0);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));return o;}
static lv_obj_t* label(lv_obj_t*p,int y,int w,const lv_font_t*f,uint32_t c){auto* o=lv_label_create(p);lv_obj_set_style_text_font(o,f,0);lv_obj_set_style_text_color(o,color(c),0);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_width(o,w);lv_obj_set_height(o,lv_font_get_line_height(f)+4);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);lv_obj_align(o,LV_ALIGN_TOP_MID,0,y);return o;}
static void show(lv_obj_t* o,bool yes){if(yes)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
static void send(Home*h,RioAction a,uint32_t value=0){if(h->cb.dispatch)h->cb.dispatch(a,value,h->cb.ctx);}
static bool redesigned(RioState s){return s!=RIO_IDLE;}
static const uint32_t* halo_colors(RioState s){using namespace rio_halo;switch(s){
 case RIO_LISTENING:case RIO_THINKING:return speaking_cn;case RIO_SEARCH:return phone;case RIO_CODE:return code;case RIO_DOCUMENT:return document;case RIO_COMPUTER:return computer;case RIO_PHONE:return phone;
 case RIO_REMINDER:return reminder;case RIO_PLAYING:return playing;case RIO_DONE:return done;case RIO_APPROVAL:return approval;case RIO_SPEAKING:return speaking_cn;
 default:return nullptr;}}
static const lv_image_dsc_t* halo_badge(RioState s){using namespace rio_halo;switch(s){
 case RIO_CODE:return &badge_code;case RIO_DOCUMENT:return &badge_document;case RIO_COMPUTER:return &badge_computer;case RIO_PHONE:return &badge_phone;case RIO_REMINDER:return &badge_reminder;
 case RIO_PLAYING:return &badge_playing;case RIO_DONE:return &badge_done;case RIO_APPROVAL:return &badge_approval;case RIO_OFFLINE:return &badge_offline;default:return nullptr;}}
static bool music(const Home*h){return h->model.state==RIO_PLAYING;}
static bool active(const Home*h){switch(h->model.state){case RIO_THINKING:case RIO_SEARCH:case RIO_CODE:case RIO_DOCUMENT:case RIO_COMPUTER:case RIO_PHONE:case RIO_REMINDER:case RIO_PLAYING:return true;default:return false;}}
static SeedMode pose_mode(RioState s){switch(s){case RIO_LISTENING:return SEED_LISTEN;case RIO_THINKING:return SEED_THINK;case RIO_SEARCH:return SEED_SEARCH;case RIO_CODE:return SEED_CODE;case RIO_DOCUMENT:return SEED_FILES;case RIO_COMPUTER:return SEED_PC;case RIO_PHONE:return SEED_PHONE;case RIO_REMINDER:return SEED_REMINDER;case RIO_SPEAKING:return SEED_SPEAK;case RIO_PLAYING:return SEED_MUSIC;case RIO_DONE:return SEED_DONE;case RIO_APPROVAL:return SEED_APPROVAL;default:return SEED_IDLE;}}
static uint32_t accent(RioState s){switch(s){case RIO_THINKING:return 0xD5C6F6;case RIO_SEARCH:return 0xA4DCC5;case RIO_CODE:return 0xA4DCC5;case RIO_DOCUMENT:return 0xD5C6F6;case RIO_COMPUTER:return 0xA8C7FA;case RIO_PHONE:return 0xA4DCC5;case RIO_REMINDER:return 0xF1CF97;case RIO_PLAYING:return 0xD4B9F8;case RIO_DONE:return 0x9FE6B8;case RIO_APPROVAL:return 0xFFD39C;case RIO_OFFLINE:return 0xF28B82;default:return 0xA8C7FA;}}
static const char* state_name(RioState s){switch(s){case RIO_IDLE:return "Ready";case RIO_LISTENING:return "Listening";case RIO_THINKING:return "Thinking";case RIO_SPEAKING:return "Speaking";case RIO_SEARCH:return "Searching";case RIO_CODE:return "Writing code";case RIO_DOCUMENT:return "Writing documents";case RIO_COMPUTER:return "Using computer";case RIO_PHONE:return "Using phone";case RIO_REMINDER:return "Setting reminder";case RIO_PLAYING:return "Listening to music";case RIO_DONE:return "Task completed";case RIO_APPROVAL:return "Needs your approval";case RIO_OFFLINE:return "Gateway offline";default:return "Ready";}}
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
static const rio_halo::RingData* ring_data(RioState s){using namespace rio_halo;switch(s){
 case RIO_LISTENING:case RIO_THINKING:return &ring_speaking_cn;case RIO_SEARCH:return &ring_phone;case RIO_CODE:return &ring_code;case RIO_DOCUMENT:return &ring_document;case RIO_COMPUTER:return &ring_computer;case RIO_PHONE:return &ring_phone;
 case RIO_REMINDER:return &ring_reminder;case RIO_PLAYING:return &ring_playing;case RIO_DONE:return &ring_done;case RIO_APPROVAL:return &ring_approval;case RIO_SPEAKING:return &ring_speaking_cn;case RIO_OFFLINE:return &ring_offline;default:return nullptr;}}
static bool load_ring(Home*h,RioState s){
 const auto* data=ring_data(s);if(!data||rio_theme::light())return false;
 if(!h->halo_pixels){
#ifdef ESP_PLATFORM
  h->halo_pixels=(uint16_t*)heap_caps_malloc(RIO_W*RIO_H*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
  h->halo_pixels=(uint16_t*)lv_malloc(RIO_W*RIO_H*2);
#endif
  if(!h->halo_pixels)return false;
  auto& d=h->halo_image;d.header.magic=LV_IMAGE_HEADER_MAGIC;d.header.cf=LV_COLOR_FORMAT_RGB565;d.header.w=RIO_W;d.header.h=RIO_H;d.header.stride=RIO_W*2;d.data_size=RIO_W*RIO_H*2;d.data=(const uint8_t*)h->halo_pixels;
 }
 if(data!=h->loaded_ring){
  size_t expected=0;for(unsigned i=0;i<data->n;i++){auto&span=data->spans[i];if(size_t(span.offset)+span.count>RIO_W*RIO_H)return false;expected+=size_t(span.count)*2;}if(expected!=data->raw_size||expected>RIO_W*RIO_H*2)return false;
#ifdef ESP_PLATFORM
  auto* raw=(uint8_t*)heap_caps_malloc(expected,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
  auto* raw=(uint8_t*)lv_malloc(expected);
#endif
  if(!raw)return false;
  const bool decoded=rio_svg_native::decode_lz4(data->packed,data->packed_size,raw,expected);
  if(decoded){memset(h->halo_pixels,0,RIO_W*RIO_H*2);const uint8_t* src=raw;
   for(unsigned i=0;i<data->n;i++){const auto&span=data->spans[i];memcpy(h->halo_pixels+span.offset,src,span.count*2);src+=span.count;}}
#ifdef ESP_PLATFORM
  heap_caps_free(raw);
#else
  lv_free(raw);
#endif
  if(!decoded)return false;
  h->loaded_ring=data;lv_image_cache_drop(&h->halo_image);lv_image_set_src(h->smooth_halo,&h->halo_image);lv_obj_invalidate(h->smooth_halo);
 }
 return true;
}
static void animate(void* var,int32_t){
 auto*h=(Home*)var;auto now=lv_tick_get();if((now-h->last_anim_tick)<33)return;h->last_anim_tick=now;
 const auto state=h->island_state.visible?(h->island_state.working?RIO_SPEAKING:RIO_IDLE):h->model.state;const bool island=h->island_state.visible,v5=redesigned(state)||island,off=state==RIO_OFFLINE;
 float t=(now-h->mode_tick)*.001f;auto p=seed_pose(h->mode,t,h->model.speech_active?.6f:0.f);
 if(t<.2f)p=seed_lerp(h->from,p,t/.2f);h->last=p;
 if(v5){
  // Keep lively eyes and breathing, but constrain motion to the reference composition.
  const bool idle_home=island&&!h->island_state.working&&!h->island_state.approval&&!h->island_state.failed&&!h->smart_state.visible&&h->model.task_count==0;
  const float scale=island?(idle_home?.78f:.65f):off?.55f:state==RIO_LISTENING?.53f:.78f;
  p.sx=scale*(1+(p.sx-1)*.16f);p.sy=scale*(1+(p.sy-1)*.16f);
  p.x*=.15f;p.y*=.15f;p.gx*=.20f;p.gy*=.20f;p.tilt*=.15f;
  if(p.open>.30f)p.open=1.f;
 }
 float fit=fminf(1.f,224.f/(H*p.sy));p.sx*=fit;p.sy*=fit;
 float bx=233+p.x,by=v5?(island?((!h->island_state.working&&!h->smart_state.visible&&!h->model.task_count)?155:177):off?121:state==RIO_LISTENING?112:142)+p.y:fmaxf(47+H*p.sy*.5f,fminf(271-H*p.sy*.5f,164+p.y));
 lv_image_set_scale_x(h->seed_obj,ri(p.sx*256));lv_image_set_scale_y(h->seed_obj,ri(p.sy*256));lv_obj_set_pos(h->seed_obj,ri(bx-W*.5f),ri(by-H*.5f));
 for(int i=0;i<2;i++){
  float ex=bx+(i?45.f:-2.5f)*p.sx+p.gx,ey=by+(v5?15.f:(i?-3.f:6.f))*p.sy+p.gy+(i?1.f:-1.f)*p.tilt;
  float dx,dy,width;if(p.open>.34f){dx=(v5?1.6f:2.55f)*p.open*p.sx;dy=7*p.open*p.sy;width=(v5?13.1f:11.4f)*p.sx*(.82f+.18f*p.open);}else{dx=(3+2*(1-p.open))*p.sx;dy=.9f;width=(2.5f+4.8f*p.open)*p.sy;}
  h->eye_points[i][0]={(lv_value_precise_t)ri(ex-dx),(lv_value_precise_t)ri(ey-dy)};h->eye_points[i][1]={(lv_value_precise_t)ri(ex+dx),(lv_value_precise_t)ri(ey+dy)};lv_line_set_points(h->eye[i],h->eye_points[i],2);lv_obj_set_style_line_width(h->eye[i],ri(width),0);
 }
 if((now-h->last_halo_tick)>=80){
  h->last_halo_tick=now;const auto* palette=halo_colors(state);
  float phase=fmodf(t*2.3f,float(N));int k=int(phase);float f=phase-k;
  float breath=.96f+.04f*cosf(t*1.15f);
  if(!lv_obj_has_flag(h->smooth_halo,LV_OBJ_FLAG_HIDDEN)){
   lv_image_set_rotation(h->smooth_halo,off?0:ri(fmodf(t*16.f,3600.f)));
   lv_obj_set_style_image_opa(h->smooth_halo,off?255:ri(255*breath*(h->island_state.expanded?.52f:1.f)),0);
  }else
  for(int j=0;j<N;j++){
   uint32_t c=0;if(palette)c=blend(palette[(j+N-k)%N],palette[(j+N-k-1)%N],f);
   else if(active(h)){float flow=.5f+.5f*cosf(j*6.283185f/N-t*1.22f);c=blend(0,accent(state),.14f+.86f*flow*flow*flow);}
   lv_obj_set_style_arc_color(h->ring[j],color(c),LV_PART_MAIN);lv_obj_set_style_arc_opa(h->ring[j],ri(255*breath),LV_PART_MAIN);
  }
 }
 if((state==RIO_SPEAKING||state==RIO_LISTENING)&&!island){const bool listening=state==RIO_LISTENING;for(int i=0;i<(listening?11:7);i++){
  const int talk[]={9,14,25,35,45,55,46,35,23,15,9};const int speak[]={8,16,24,20,30,21,11};
  int ht=(listening?talk[i]:speak[i])+ri(3*sinf(t*8+i*.6f));lv_obj_set_size(h->wave[i],listening?6:5,ht);
  lv_obj_set_pos(h->wave[i],(listening?183:204)+9*i,(listening?214:247)-ht/2);
 }}
}
static void center_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED){h->press_tick=lv_tick_get();h->center_fired=false;h->center_pressed=true;}else if(c==LV_EVENT_PRESSING||c==LV_EVENT_LONG_PRESSED){if(h->center_pressed&&!h->center_fired&&lv_tick_elaps(h->press_tick)>=550){h->center_fired=true;send(h,RIO_ACT_APPS);}}else if(c==LV_EVENT_RELEASED||c==LV_EVENT_PRESS_LOST){bool held=h->center_pressed&&lv_tick_elaps(h->press_tick)>=550;bool fire=c==LV_EVENT_RELEASED&&h->center_pressed&&!h->center_fired;h->center_pressed=false;if(fire){h->center_fired=true;send(h,held?RIO_ACT_APPS:h->model.state==RIO_SPEAKING?RIO_ACT_STOP:RIO_ACT_CHAT);}}}
static void task_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,h->model.state==RIO_OFFLINE?RIO_ACT_RECONNECT:music(h)?RIO_ACT_PLAYLIST:RIO_ACT_TASKS);}
static void shortcut_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);auto*o=lv_event_get_target_obj(e);const uint32_t apps[]={RIO_APP_CLOCK,RIO_APP_TIMER,RIO_APP_LOCAL_MUSIC,RIO_APP_ALARM};for(int i=0;i<4;i++)if(o==h->offline_apps[i])send(h,RIO_ACT_DETAIL,apps[i]);}
static void talk_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED&&!h->talk_pressed){h->talk_pressed=true;send(h,RIO_ACT_TALK_START);}else if((c==LV_EVENT_RELEASED||c==LV_EVENT_PRESS_LOST)&&h->talk_pressed){h->talk_pressed=false;send(h,RIO_ACT_TALK_END);}}
static void island_changed(void*ctx){auto*h=(Home*)ctx;rio_home_refresh(h->view,&h->model);}
static void task_settings_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,RIO_ACT_ISLAND_SETTINGS);}
static void island_task_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);if(h->model.page==RIO_TASKS)rio_island_toggle(h->island);else send(h,RIO_ACT_TASKS);}
static void island_apps_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,RIO_ACT_APPS);}
static void agent_settings_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,RIO_ACT_AGENT_SETTINGS);}
static void voice_cancel_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,RIO_ACT_STOP);}
static void voice_keyboard_event(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);send(h,RIO_ACT_STOP);send(h,RIO_ACT_CHAT);}
static void cleanup(lv_event_t*e){auto*h=(Home*)lv_event_get_user_data(e);lv_anim_delete(h,animate);rio_island_destroy(h->island);rio_smart_island_destroy(h->smart);if(h->halo_pixels){lv_image_cache_drop(&h->halo_image);
#ifdef ESP_PLATFORM
 heap_caps_free(h->halo_pixels);
#else
 lv_free(h->halo_pixels);
#endif
 }delete h;}
}
extern "C" const lv_image_dsc_t* rio_seed_image_src(void){return &seed;}
extern "C" lv_obj_t* rio_home_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks){
 auto* h=new(std::nothrow) Home;if(!h)return nullptr;h->cb=callbacks;auto* v=box(parent,0,0,RIO_W,RIO_H,0,0);h->view=v;lv_obj_set_user_data(v,h);lv_obj_add_event_cb(v,cleanup,LV_EVENT_DELETE,h);
 for(int j=0;j<N;j++)h->ring[j]=arc(v,466,17,j*6,j*6+6);
 for(int j=0;j<12;j++){h->offline_ring[j]=arc(v,450,5,j*30+6,j*30+20);lv_obj_set_style_arc_rounded(h->offline_ring[j],true,LV_PART_MAIN);lv_obj_set_style_arc_color(h->offline_ring[j],color(0x442D2D),LV_PART_MAIN);}
 h->smooth_halo=lv_image_create(v);lv_obj_set_pos(h->smooth_halo,0,0);lv_obj_remove_flag(h->smooth_halo,LV_OBJ_FLAG_CLICKABLE);show(h->smooth_halo,false);
 h->clock=label(v,20,150,&rio_google_sans_20,0xE8E7ED);h->demo=label(v,30,68,FONT_SMALL,0x777983);lv_obj_align(h->demo,LV_ALIGN_TOP_LEFT,283,30);
 h->seed_obj=lv_image_create(v);lv_image_set_src(h->seed_obj,&seed);lv_image_set_pivot(h->seed_obj,W/2,H/2);lv_obj_remove_flag(h->seed_obj,LV_OBJ_FLAG_CLICKABLE);
 for(int i=0;i<2;i++){h->eye[i]=lv_line_create(v);lv_obj_remove_style_all(h->eye[i]);lv_obj_set_pos(h->eye[i],0,0);lv_obj_set_size(h->eye[i],RIO_W,RIO_H);lv_obj_set_style_line_color(h->eye[i],color(0x171622),0);lv_obj_set_style_line_rounded(h->eye[i],true,0);lv_obj_remove_flag(h->eye[i],LV_OBJ_FLAG_CLICKABLE);}
 h->badge=box(v,319,208,46,46,0xA8C7FA,23);for(auto &line:h->badge_lines){line=lv_line_create(h->badge);lv_obj_remove_style_all(line);lv_obj_set_pos(line,0,0);lv_obj_set_size(line,46,46);lv_obj_set_style_line_color(line,color(0x0B2036),0);lv_obj_set_style_line_width(line,3,0);lv_obj_set_style_line_rounded(line,true,0);lv_obj_remove_flag(line,LV_OBJ_FLAG_CLICKABLE);}
 h->badge_img=lv_image_create(v);lv_obj_remove_flag(h->badge_img,LV_OBJ_FLAG_CLICKABLE);
 const lv_image_dsc_t* shortcuts[]={&rio_halo::shortcut_0,&rio_halo::shortcut_1,&rio_halo::shortcut_2,&rio_halo::shortcut_3};
 for(int i=0;i<4;i++){auto*o=lv_image_create(v);h->offline_apps[i]=o;lv_image_set_src(o,shortcuts[i]);lv_obj_set_pos(o,138+50*i,258);lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(o,shortcut_event,LV_EVENT_CLICKED,h);}
 for(int i=0;i<11;i++)h->wave[i]=box(v,204+9*i,239,5,16,0xA8C7FA,3);
 h->status=label(v,291,330,home_text_font(FONT_LARGE),0xC6C6C6);h->caption=label(v,325,348,home_text_font(FONT_MEDIUM),0x8E9099);h->transcript=label(v,350,304,home_text_font(FONT_SMALL),0xE8E7ED);lv_label_set_long_mode(h->transcript,LV_LABEL_LONG_MODE_WRAP);lv_obj_set_height(h->transcript,38);
 // Tap Seed for type mode; hold Seed for Applications. Bottom pills are separate targets.
 h->touch=box(v,75,77,316,205,0,0);lv_obj_set_style_bg_opa(h->touch,LV_OPA_TRANSP,0);lv_obj_add_flag(h->touch,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->touch,center_event,LV_EVENT_ALL,h);
 h->tasks=box(v,158,394,150,52,0x2C2D32,24);lv_obj_add_flag(h->tasks,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->tasks,task_event,LV_EVENT_SHORT_CLICKED,h);lv_obj_add_event_cb(h->tasks,task_settings_event,LV_EVENT_LONG_PRESSED,h);h->tasks_label=label(h->tasks,13,140,FONT_MEDIUM,0xE8E7ED);lv_obj_center(h->tasks_label);h->dot=box(h->tasks,17,20,8,8,0xA8C7FA,4);h->reconnect_icon=label(h->tasks,14,20,&lv_font_montserrat_16,0x0B2036);lv_label_set_text(h->reconnect_icon,LV_SYMBOL_REFRESH);
 for(auto* o:h->offline_apps)lv_obj_move_foreground(o);
 h->talk=box(v,246,394,86,52,0xA8C7FA,24);lv_obj_add_flag(h->talk,LV_OBJ_FLAG_CLICKABLE);auto* tl=label(h->talk,14,82,FONT_MEDIUM,0x0B2036);lv_label_set_text(tl,"Talk");lv_obj_center(tl);lv_obj_add_event_cb(h->talk,talk_event,LV_EVENT_ALL,h);
 const lv_image_dsc_t* ui_icons[]={&rio_island_icons::tasks,&rio_island_icons::mic,&rio_island_icons::apps};
 const int xx[]={132,197,278},yy[]={344,336,344};
 for(int i=0;i<3;i++){auto*o=lv_image_create(v);h->island_controls[i]=o;lv_image_set_src(o,ui_icons[i]);lv_obj_set_pos(o,xx[i],yy[i]);lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);}
 lv_obj_add_event_cb(h->island_controls[0],island_task_event,LV_EVENT_SHORT_CLICKED,h);lv_obj_add_event_cb(h->island_controls[0],task_settings_event,LV_EVENT_LONG_PRESSED,h);
 lv_obj_add_event_cb(h->island_controls[1],talk_event,LV_EVENT_ALL,h);
 lv_obj_add_event_cb(h->island_controls[2],island_apps_event,LV_EVENT_SHORT_CLICKED,h);lv_obj_add_event_cb(h->island_controls[2],agent_settings_event,LV_EVENT_LONG_PRESSED,h);
 h->voice_cancel=box(v,128,347,54,54,27,0x202126);auto* cancel=label(h->voice_cancel,15,54,&lv_font_montserrat_20,0xE8E7ED);lv_label_set_text(cancel,LV_SYMBOL_CLOSE);lv_obj_center(cancel);lv_obj_add_flag(h->voice_cancel,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->voice_cancel,voice_cancel_event,LV_EVENT_CLICKED,h);
 h->voice_keyboard=box(v,284,347,54,54,27,0x202126);auto* keyboard=label(h->voice_keyboard,15,54,&lv_font_montserrat_20,0xE8E7ED);lv_label_set_text(keyboard,LV_SYMBOL_KEYBOARD);lv_obj_center(keyboard);lv_obj_add_flag(h->voice_keyboard,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->voice_keyboard,voice_keyboard_event,LV_EVENT_CLICKED,h);

 h->frost_seed=lv_image_create(v);lv_image_set_src(h->frost_seed,&rio_frost::seed);lv_image_set_scale(h->frost_seed,512);lv_obj_set_pos(h->frost_seed,189,133);lv_obj_remove_flag(h->frost_seed,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_style_image_opa(h->frost_seed,145,0);show(h->frost_seed,false);
 h->frost_controls=lv_image_create(v);lv_image_set_src(h->frost_controls,&rio_frost::controls);lv_image_set_scale(h->frost_controls,512);lv_obj_set_pos(h->frost_controls,176,346);lv_obj_remove_flag(h->frost_controls,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_style_image_opa(h->frost_controls,191,0);show(h->frost_controls,false);
 h->island=rio_island_create(v,callbacks,island_changed,h);
 h->smart=rio_smart_island_create(v,callbacks,island_changed,h);
 h->mode_tick=lv_tick_get();if(model)rio_home_refresh(v,model);lv_anim_t a;lv_anim_init(&a);lv_anim_set_var(&a,h);lv_anim_set_exec_cb(&a,animate);lv_anim_set_values(&a,0,1000);lv_anim_set_duration(&a,1000);lv_anim_set_repeat_count(&a,LV_ANIM_REPEAT_INFINITE);lv_anim_start(&a);return v;
}
extern "C" void rio_home_refresh(lv_obj_t* view,const RioModel* model){
 if(!view||!model)return;auto*h=(Home*)lv_obj_get_user_data(view);if(!h)return;
 auto old=h->model.state;h->model=*model;auto m=pose_mode(model->state);if(m!=h->mode||old!=model->state){h->from=h->last;h->mode=m;h->mode_tick=lv_tick_get();}
 h->island_state=rio_island_refresh(h->island,model);
 if(model->page==RIO_HOME&&!(model->island_mask&RIO_ISLAND_TASKS)&&!model->approval_valid){rio_island_hide(h->island);h->island_state={};}
 h->smart_state=rio_smart_island_refresh(h->smart,model,h->island_state.visible);
 if(h->smart_state.visible){rio_island_hide(h->island);h->island_state.visible=true;h->island_state.expanded=h->smart_state.expanded;}
 if(model->page==RIO_HOME&&model->state==RIO_IDLE&&!h->island_state.visible)h->island_state.visible=true;
 auto state=model->state;bool listen=state==RIO_LISTENING,v5=redesigned(state),off=state==RIO_OFFLINE,approve=state==RIO_APPROVAL,done=state==RIO_DONE,speak=state==RIO_SPEAKING;
 lv_label_set_text(h->clock,model->time[0]?model->time:"--:--");show(h->demo,model->demo&&!v5);lv_label_set_text(h->demo,"DEMO");
 uint32_t a=accent(state);unsigned count=0;for(unsigned i=0;i<model->task_count&&i<RIO_MAX_TASKS;i++)if(model->tasks[i].state==RIO_TASK_RUNNING||model->tasks[i].state==RIO_TASK_WAITING||model->tasks[i].state==RIO_TASK_PAUSED)count++;
 const RioTask* focus=nullptr;for(unsigned i=0;i<model->task_count&&i<RIO_MAX_TASKS;i++){const auto& task=model->tasks[i];if(task.state==RIO_TASK_RUNNING&&(!focus||task.id==model->selected_task))focus=&task;}
 const char* status=state_name(state);
 if(!v5&&model->status[0])status=model->status;
 if(speak&&model->status[0])status=model->status;
 const bool plan_unknown=state==RIO_IDLE&&!std::strncmp(model->status,"Plan outcome unconfirmed",24);
 if(plan_unknown)status=rio_ui_i18n::caption("Plan unconfirmed");
 // Localized speech labels and model-supplied text remain live, never part of the image.
 lv_label_set_text(h->status,status);
 lv_obj_set_style_text_color(h->status,color((approve||done||off||state==RIO_CODE)?a:0xE8E7ED),0);
 lv_obj_set_style_text_font(h->status,v5?home_text_font(&rio_google_sans_bold_26):home_text_font(FONT_LARGE),0);
 lv_obj_set_height(h->status,v5?38:40);lv_obj_set_width(h->status,384);lv_obj_align(h->status,LV_ALIGN_TOP_MID,0,off?197:(v5?265:291));
 char hint[192]{};
 if(off)snprintf(hint,sizeof hint,"Still works on your wrist");
 else if(approve)snprintf(hint,sizeof hint,"Review in Tasks");
 else if(done)snprintf(hint,sizeof hint,"Result is ready in Tasks");
 else if(speak&&model->transcript[0])(void)rio_chat_text::copy(hint,sizeof hint,model->transcript,true);
 else if(speak)snprintf(hint,sizeof hint,"Tap to stop");
 else if(music(h))snprintf(hint,sizeof hint,"%.63s",model->track);
 else if(focus&&active(h)&&state!=RIO_THINKING&&focus->progress>=0&&focus->progress<=100)snprintf(hint,sizeof hint,count>1?"%d%% done · %u active":"%d%% done",focus->progress,count);
 else if(plan_unknown)snprintf(hint,sizeof hint,"Check Tasks or schedules");
 else if(state==RIO_IDLE&&!model->transcript[0])snprintf(hint,sizeof hint,"Tap: chat   Hold: apps");
 else if(count>1)snprintf(hint,sizeof hint,"%u tasks in progress",count);
 else if(active(h))snprintf(hint,sizeof hint,"Working on your request");
 lv_obj_set_style_text_font(h->caption,v5?home_text_font(&rio_google_sans_14):home_text_font(FONT_MEDIUM),0);lv_obj_set_height(h->caption,25);
 lv_obj_align(h->caption,LV_ALIGN_TOP_MID,0,off?232:(v5?302:325));lv_label_set_text(h->caption,hint);
 lv_label_set_text(h->transcript,model->transcript);show(h->transcript,!v5&&model->transcript[0]&&(state==RIO_LISTENING||state==RIO_IDLE));
 bool talk=state==RIO_IDLE||state==RIO_LISTENING||h->talk_pressed;show(h->talk,talk);
 int tw=off?210:talk?100:150;lv_obj_set_size(h->tasks,tw,52);lv_obj_set_pos(h->tasks,off?128:talk?134:158,off?330:v5?350:394);lv_obj_set_style_radius(h->tasks,26,0);
 lv_obj_set_style_bg_color(h->tasks,rio_theme::light()?color(approve?0xFFD39C:off?0xA8C7FA:0x1F2025):lv_color_hex(approve?0xFFD39C:off?0xA8C7FA:0x202028),0);
 lv_obj_set_width(h->tasks_label,tw-10);lv_obj_set_style_text_font(h->tasks_label,v5?&rio_google_sans_bold_16:FONT_MEDIUM,0);lv_obj_set_height(h->tasks_label,26);lv_obj_align(h->tasks_label,LV_ALIGN_CENTER,0,v5?4:0);
 lv_obj_set_style_text_color(h->tasks_label,color(approve?0x30200C:off?0x0B2036:0xE8E7ED),0);
 char title[24];if(off)snprintf(title,sizeof title,"Reconnect");else if(music(h))snprintf(title,sizeof title,"Playlists");else if(approve||model->approval_valid)snprintf(title,sizeof title,"Review");else if(done)snprintf(title,sizeof title,"Open");else if(count)snprintf(title,sizeof title,"Tasks %u",count);else snprintf(title,sizeof title,"Tasks");
 show(h->reconnect_icon,off);if(off){lv_obj_align(h->reconnect_icon,LV_ALIGN_LEFT_MID,50,2);lv_obj_align(h->tasks_label,LV_ALIGN_CENTER,13,4);}lv_label_set_text(h->tasks_label,title);
 bool show_dot=v5&&!off&&!approve&&!done&&!music(h);
 show(h->dot,show_dot);lv_obj_set_pos(h->dot,count?34:44,22);lv_obj_set_style_bg_color(h->dot,color(a),0);if(show_dot)lv_obj_align(h->tasks_label,LV_ALIGN_CENTER,9,4);
 auto* icon=halo_badge(state);show(h->badge,state==RIO_THINKING||state==RIO_SEARCH);if(state==RIO_THINKING||state==RIO_SEARCH){lv_obj_set_pos(h->badge,282,172);lv_obj_set_style_border_width(h->badge,3,0);lv_obj_set_style_border_color(h->badge,color(0),0);}show(h->badge_img,icon!=nullptr);
 if(icon){lv_image_set_src(h->badge_img,icon);lv_obj_set_pos(h->badge_img,off?262:282,off?150:172);}
 lv_obj_set_style_bg_color(h->badge,color(a),0);badge_draw(h,state);
 lv_obj_set_style_image_recolor(h->seed_obj,lv_color_hex(0x808080),0);lv_obj_set_style_image_recolor_opa(h->seed_obj,off?LV_OPA_70:LV_OPA_TRANSP,0);
 const bool local_shortcut=model->device_profile!=RIO_PROFILE_WAVESHARE_146||rio_local_view().count>0;
 for(int i=0,slot=0;i<4;i++){
  const bool visible=local_shortcut||i!=2;show(h->offline_apps[i],off&&visible);
  if(visible)lv_obj_set_x(h->offline_apps[i],(local_shortcut?138:163)+50*slot++);
 }for(int i=0;i<11;i++)show(h->wave[i],listen||(speak&&i<7));bool smooth=load_ring(h,state);show(h->smooth_halo,smooth);
 for(auto* o:h->offline_ring)show(o,off&&!smooth);
 for(auto* o:h->ring){show(o,!smooth&&!off&&(halo_colors(state)||active(h)));lv_obj_set_style_arc_width(o,v5?17:8,LV_PART_MAIN);}
 const bool island=h->island_state.visible;show(h->voice_cancel,listen&&!island);show(h->voice_keyboard,listen&&!island);
 for(auto*o:h->island_controls)show(o,island&&!h->island_state.expanded);show(h->tasks,!island);
 show(h->frost_seed,island&&h->island_state.expanded);show(h->frost_controls,island&&h->island_state.expanded);
 show(h->seed_obj,!island||!h->island_state.expanded);for(auto*o:h->eye)show(o,!island||!h->island_state.expanded);
 if(island){
  show(h->demo,false);show(h->tasks,false);show(h->talk,false);show(h->badge,false);show(h->badge_img,false);show(h->transcript,false);
  for(auto*o:h->wave)show(o,false);for(auto*o:h->offline_apps)show(o,false);for(auto*o:h->offline_ring)show(o,false);
  show(h->touch,!h->island_state.expanded);show(h->status,!h->island_state.expanded);show(h->caption,!h->island_state.expanded);
  char summary[60];if(h->island_state.approval)snprintf(summary,sizeof summary,"Waiting for you");
  else if(h->island_state.active)snprintf(summary,sizeof summary,"Working on %u task%s",h->island_state.active,h->island_state.active==1?"":"s");
  else if(h->island_state.failed)snprintf(summary,sizeof summary,"%u task%s failed",h->island_state.failed,h->island_state.failed==1?"":"s");
  else snprintf(summary,sizeof summary,"Ready");
  lv_label_set_text(h->status,summary);lv_obj_set_style_text_font(h->status,&rio_google_sans_20,0);lv_obj_set_style_text_color(h->status,color(0xE8E7ED),0);lv_obj_align(h->status,LV_ALIGN_TOP_MID,0,264);
  lv_label_set_text(h->caption,"Hold BOOT or the mic to talk");lv_obj_set_style_text_font(h->caption,&rio_google_sans_14,0);lv_obj_align(h->caption,LV_ALIGN_TOP_MID,0,295);
  bool flow=(h->island_state.working&&!h->island_state.approval)||(h->island_state.approval&&h->island_state.expanded);bool loaded=flow&&load_ring(h,RIO_SPEAKING);show(h->smooth_halo,loaded);
  for(auto*o:h->ring)show(o,flow&&!loaded);
 }else{show(h->touch,true);show(h->status,true);show(h->caption,true);}
 if(listen&&!island){
  show(h->tasks,false);show(h->talk,false);show(h->badge,false);show(h->badge_img,false);show(h->status,false);
  lv_obj_set_style_text_font(h->caption,&rio_google_sans_14,0);lv_obj_align(h->caption,LV_ALIGN_TOP_MID,0,302);lv_label_set_text(h->caption,"Listening… release to send");
  show(h->transcript,true);lv_obj_set_style_text_font(h->transcript,home_text_font(&rio_google_sans_20),0);lv_obj_set_width(h->transcript,306);lv_obj_set_height(h->transcript,56);lv_obj_align(h->transcript,LV_ALIGN_TOP_MID,0,246);lv_label_set_text(h->transcript,model->transcript[0]?model->transcript:"Speak to RIO");
 }

 if(model->page==RIO_TASKS&&!model->task_detail_open){
  show(h->seed_obj,false);for(auto*o:h->eye)show(o,false);show(h->frost_seed,false);show(h->frost_controls,false);show(h->status,false);show(h->caption,false);show(h->touch,false);show(h->smooth_halo,false);
  for(auto*o:h->ring)show(o,false);for(auto*o:h->offline_ring)show(o,false);for(auto*o:h->island_controls)show(o,false);
 }
 h->last_anim_tick=lv_tick_get()-33;h->last_halo_tick=lv_tick_get()-80;animate(h,0);
}

extern "C" bool rio_home_island_turn(lv_obj_t*v,int delta){auto*h=v?(Home*)lv_obj_get_user_data(v):nullptr;return h&&rio_smart_island_turn(h->smart,delta);}
extern "C" bool rio_home_island_click(lv_obj_t*v){auto*h=v?(Home*)lv_obj_get_user_data(v):nullptr;return h&&rio_smart_island_click(h->smart);}
extern "C" bool rio_home_smart_visible(lv_obj_t*v){auto*h=v?(Home*)lv_obj_get_user_data(v):nullptr;return h&&h->smart_state.visible;}
