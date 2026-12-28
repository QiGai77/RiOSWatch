#include "rio_svg_native.h"
#if __has_include("src/misc/cache/instance/lv_image_cache.h")
#include "src/misc/cache/instance/lv_image_cache.h"
#else
#include "misc/cache/instance/lv_image_cache.h"
#endif
#include "../assets/rio_font_cjk.h"
#include "rio_ui_fonts.h"
#include "rio_ui_i18n.h"
#include <cstring>
#include <vector>
#include <algorithm>
#include <new>
#include <memory>
#include <cstdlib>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_42)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)
namespace rio_svg_native {
struct Art {lv_image_dsc_t d{};uint8_t* raw=nullptr;unsigned index=0;};
struct Binding{struct View* v;const char* action;};
struct View{lv_obj_t* frame=nullptr;const Screen* screen=nullptr;Config cfg{};std::vector<lv_obj_t*> nodes;std::vector<Art*> art;std::vector<Binding*> events;unsigned bytes=0,fail=0;};
static uint8_t* mem(size_t n){
#ifdef ESP_PLATFORM
 return static_cast<uint8_t*>(heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
 return static_cast<uint8_t*>(std::malloc(n));
#endif
}
static void release(void* p){
#ifdef ESP_PLATFORM
 heap_caps_free(p);
#else
 std::free(p);
#endif
}
// Independent bounded LZ4 block decompressor. No external library needed on the target.
bool decode_lz4(const uint8_t* src,size_t len,uint8_t* dst,size_t cap){
 size_t i=0,o=0;auto ext=[&](size_t& n){if(n!=15)return true;unsigned x;do{if(i>=len)return false;x=src[i++];if(n>cap||x>cap-n)return false;n+=x;}while(x==255);return true;};
 while(i<len){unsigned token=src[i++];size_t lit=token>>4;if(!ext(lit)||lit>len-i||lit>cap-o)return false;std::memcpy(dst+o,src+i,lit);o+=lit;i+=lit;if(i==len)return o==cap;if(i+2>len)return false;unsigned off=src[i]|unsigned(src[i+1])<<8;i+=2;if(!off||off>o)return false;size_t match=token&15;if(!ext(match)||cap-o<4||match>cap-o-4)return false;match+=4;for(size_t n=0;n<match;n++){dst[o]=dst[o-off];++o;}}
 return o==cap;
}
static void clean(lv_event_t* e){auto*v=static_cast<View*>(lv_event_get_user_data(e));for(auto*a:v->art){lv_image_cache_drop(&a->d);release(a->raw);delete a;}for(auto*b:v->events)delete b;delete v;}
static void on_action(lv_event_t* e){auto*b=static_cast<Binding*>(lv_event_get_user_data(e));auto code=lv_event_get_code(e);if(b->v->cfg.action)b->v->cfg.action(b->action,code,b->v->cfg.action_ctx);}
static void no_style(lv_obj_t* o){lv_obj_remove_style_all(o);lv_obj_set_style_pad_all(o,0,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);}
static bool load_art(View* v,lv_obj_t* o,unsigned index){
 if(index>=asset_count||!v->cfg.read)return false;
 for(auto*q:v->art)if(q->index==index){lv_image_set_src(o,&q->d);return true;}
 const auto&a=assets[index];unsigned padded=(a.w+1u)&~1u;unsigned bytes=a.format==1?padded*a.h*3u:unsigned(a.w)*a.h*4u;
 if(a.format>1||a.raw_size!=bytes||a.raw_size>466u*466u*4u||a.compressed_size>a.raw_size+4096)return false;
 std::unique_ptr<uint8_t,void(*)(void*)> z(mem(a.compressed_size),release);auto*q=new(std::nothrow) Art;if(!z||!q){delete q;return false;}q->raw=mem(a.raw_size);
 if(!q->raw||!v->cfg.read(a.offset,z.get(),a.compressed_size,v->cfg.read_ctx)||!decode_lz4(z.get(),a.compressed_size,q->raw,a.raw_size)){release(q->raw);delete q;return false;}
 q->d.header.magic=LV_IMAGE_HEADER_MAGIC;q->index=index;q->d.header.cf=a.format==1?LV_COLOR_FORMAT_RGB565A8:LV_COLOR_FORMAT_ARGB8888;q->d.header.w=a.w;q->d.header.h=a.h;q->d.header.stride=a.format==1?padded*2:a.w*4;q->d.data_size=a.raw_size;q->d.data=q->raw;
 lv_image_set_src(o,&q->d);v->art.push_back(q);v->bytes+=a.raw_size;return true;
}
// Runtime source-label typography. Source reference fixtures retain their original
// glyph outlines. For standalone heading, subtitle or control labels the Google
// Sans face reuses the measured safe layout region; never re-measure custom glyphs.
struct LiveText {const char*text;const lv_font_t*font;int x,w,y;};
static LiveText live_label(const Screen&screen,const Node&n){
 if(n.slot||!n.semantic)return {};const char*t=n.semantic;
 if(!strncmp(screen.id,"1-core/",7)){
   // The central title/subtitle regions are single independent LVGL labels.
   if(n.y>=260&&n.y<=269&&n.x>=100&&n.x<220&&!strstr(screen.id,"expanded")&&!strstr(screen.id,"tasks-list")){
     if(!strcmp(t,"Needs your approVal"))t="Needs your approval";
     return {t,rio_ui_fonts::text(26,true),55,356,n.y-1};
   }
   if(n.y>=296&&n.y<=305&&n.x>=100&&n.x<=200&&(!strcmp(t,"Hold the crown and talk to RIO")||!strcmp(t,"Working on your request")||!strcmp(t,"Tap to stop")||!strcmp(t,"Review in Tasks")||!strcmp(t,"Result is ready in Tasks"))){
     if(!strcmp(t,"Hold the crown and talk to RIO"))t="Hold BOOT or the mic to talk";
     return {t,rio_ui_fonts::text(14),54,358,n.y};
   }
   if(n.y>=365&&n.y<=369&&n.x>=195&&n.x<250&&(!strcmp(t,"Tasks")||!strcmp(t,"Tasks 2")||!strcmp(t,"ReView")||!strcmp(t,"Open"))){
     if(!strcmp(t,"ReView"))t="Review";return {t,rio_ui_fonts::text(16,true),157,151,n.y};
   }
 }
 if(!strncmp(screen.id,"4-onboarding/",13)){
   if((!strcmp(t,"Which language?")||!strcmp(t,"What should I call you?")||!strcmp(t,"How should I work?")||!strcmp(t,"Three moves"))&&n.y<160)
     return {t,rio_ui_fonts::text(18,true),73,320,n.y};
 }
 return {};
}
View* create(lv_obj_t* parent,unsigned id,Config cfg){
 if(!parent||id>=screen_count)return nullptr;auto*v=new(std::nothrow) View;if(!v)return nullptr;v->cfg=cfg;v->screen=&screens[id];v->frame=lv_obj_create(parent);no_style(v->frame);lv_obj_set_size(v->frame,466,466);lv_obj_set_style_bg_color(v->frame,lv_color_black(),0);lv_obj_set_style_bg_opa(v->frame,LV_OPA_COVER,0);
 lv_obj_add_event_cb(v->frame,clean,LV_EVENT_DELETE,v);v->nodes.reserve(v->screen->count);
 for(unsigned i=0;i<v->screen->count;i++){
  const Node& n=v->screen->nodes[i];lv_obj_t*o=nullptr;
  int nx=n.x,ny=n.y;
  if(n.kind==LABEL){o=lv_label_create(v->frame);no_style(o);const lv_font_t*font=fonts[n.index];const char*txt=(!cfg.design_fixture&&n.slot)?"—":n.text;
   LiveText live{};if(!cfg.design_fixture)live=live_label(*v->screen,n);
   if(live.font){font=live.font;txt=live.text;nx=live.x;ny=live.y;}
   const char* localized=(!cfg.design_fixture&&!n.slot)?rio_ui_i18n::caption(txt):txt;
   if(localized!=txt){font=rio_ui_fonts::text(font->line_height>=27?26:font->line_height>=20?18:14,font->line_height>=27);}
   lv_obj_set_style_text_font(o,font,0);lv_obj_set_style_text_color(o,lv_color_hex(n.color),0);lv_obj_set_style_text_opa(o,n.opa,0);lv_label_set_text(o,localized);lv_obj_set_size(o,live.font?live.w:LV_SIZE_CONTENT,LV_SIZE_CONTENT);if(live.font)lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);}
  else if(n.kind==ART){o=lv_image_create(v->frame);no_style(o);if(!load_art(v,o,n.index)){v->fail++;lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}}
  else{o=n.kind==BUTTON?lv_button_create(v->frame):lv_obj_create(v->frame);no_style(o);lv_obj_set_size(o,n.w,n.h);lv_obj_set_style_radius(o,n.radius,0);lv_obj_set_style_bg_color(o,lv_color_hex(n.color),0);lv_obj_set_style_bg_opa(o,n.kind==HIT?LV_OPA_TRANSP:n.opa,0);
   if(n.kind==GRAD){lv_obj_set_style_bg_grad_color(o,lv_color_hex(n.gradient),0);lv_obj_set_style_bg_grad_dir(o,LV_GRAD_DIR_VER,0);lv_obj_set_style_border_color(o,lv_color_hex(n.border),0);lv_obj_set_style_border_width(o,1,0);lv_obj_set_style_border_opa(o,LV_OPA_COVER,0);}
   if(n.action){auto*b=new(std::nothrow) Binding{v,n.action};if(b){v->events.push_back(b);lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(o,on_action,LV_EVENT_CLICKED,b);if(!std::strcmp(n.action,"talk")){lv_obj_add_event_cb(o,on_action,LV_EVENT_PRESSED,b);lv_obj_add_event_cb(o,on_action,LV_EVENT_RELEASED,b);lv_obj_add_event_cb(o,on_action,LV_EVENT_PRESS_LOST,b);}}}
  }
  lv_obj_set_pos(o,nx,ny);v->nodes.push_back(o);
 }
 return v;
}
lv_obj_t* root(View*v){return v?v->frame:nullptr;}lv_obj_t* node(View*v,unsigned i){return v&&i<v->nodes.size()?v->nodes[i]:nullptr;}
unsigned find_screen(const char* id){for(unsigned i=0;id&&i<screen_count;i++)if(!std::strcmp(id,screens[i].id))return i;return screen_count;}
static const lv_font_t* dynamic_font(const lv_font_t* old){
 static lv_font_t f42=rio_google_sans_42,f26=rio_google_sans_bold_26,f20=rio_google_sans_20,f18=rio_google_sans_18,f16=rio_google_sans_16,f14=rio_google_sans_14;for(auto*f:{&f42,&f26,&f20,&f18,&f16,&f14})f->fallback=&rio_font_cjk;const unsigned h=old->line_height;if(h>=43)return &f42;if(h>=29)return &f26;if(h>=24)return &f20;if(h>=21)return &f18;if(h>=18)return &f16;return &f14;
}
bool set_text_index(View*v,unsigned i,const char*t){if(!v||i>=v->nodes.size()||v->screen->nodes[i].kind!=LABEL||!t)return false;auto*o=v->nodes[i];const auto*f=dynamic_font(fonts[v->screen->nodes[i].index]);lv_obj_set_style_text_font(o,f,0);lv_label_set_text(o,t);return true;}
bool set_text(View*v,const char*slot,const char*t){if(!v||!slot)return false;bool ok=false;for(unsigned i=0;i<v->screen->count;i++){auto*s=v->screen->nodes[i].slot;if(s&&!std::strcmp(s,slot))ok=set_text_index(v,i,t)||ok;}return ok;}
bool set_width(View*v,unsigned i,int width){auto*o=node(v,i);if(!o||width<0||width>466)return false;lv_obj_set_width(o,width);return true;}
unsigned decoded_bytes(const View*v){return v?v->bytes:0;}unsigned failed_assets(const View*v){return v?v->fail:0;}bool is_fixture(const View*v){return v&&v->cfg.design_fixture;}void destroy(View*v){if(v&&v->frame)lv_obj_delete(v->frame);}
}
