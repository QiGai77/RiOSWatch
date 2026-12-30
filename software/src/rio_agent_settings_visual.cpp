#include "rio_ui_i18n.h"
#include "rio_agent_settings_visual.h"
#include "rio_theme.h"
#include "rio_svg_bridge.h"
#include "rio_svg_native.h"
#include "rio_app.h"
#include "../assets/rio_font_cjk.h"
#include <cstdio>
#include <cstring>
#include <new>
#include <algorithm>
#include <cmath>

LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_42)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)

namespace {
constexpr uint32_t BLACK=0x000000,CARD=0x16171B,LINE=0x272930,TXT=0xE8E7ED,MUTE=0xA4A5B1,DIM=0x727680,BLUE=0xA8C7FA,GREEN=0xA0E6BD,TEAL=0xA4DACA,PURPLE=0xCEB5F0,GOLD=0xFFD39C,RED=0xF58D85,CYAN=0x9CDAEA;
enum Screen {Dashboard, Models, ModelDetail, Routing, Gateway, Approvals, Memory, Usage, Alerts, Personalization, Remember, Memories, Connectors, ToolApproval, Skills, Learn, Scheduled, NewSchedule, History, Recap, More, Voice};
struct View;
struct Binding {View* v; int screen; RioAction action; uint32_t value; lv_obj_t* obj;};
struct View {
 lv_obj_t* root=nullptr; lv_obj_t* clock=nullptr; RioCallbacks cb{}; RioModel data{};
 Screen page=Dashboard; Screen stack[8]{}; unsigned depth=0; Binding bindings[72]{}; unsigned used=0; unsigned selected=0,offset=0; bool crown_focus=false;rio_svg_native::View* svg_scene=nullptr;int schedule_min=480,schedule_title=0;uint8_t schedule_days=127;int quiet_start=1320,quiet_end=420;bool quiet_enabled=false,quiet_dirty=false,schedule_dirty=false;
 bool quiet_submitted=false,quiet_acked=false,quiet_sent_enabled=false;int quiet_sent_start=0,quiet_sent_end=0,quiet_sent_offset=0;uint32_t quiet_sent_epoch=0;
 bool schedule_submitted=false;int schedule_sent_min=0,schedule_sent_title=0,schedule_sent_offset=0;uint8_t schedule_sent_days=0;uint32_t schedule_sent_epoch=0;
};
void draw(View*);
void edit(View*,unsigned);
lv_color_t col(uint32_t x){return rio_theme::color(x);}
const lv_font_t* font(int n){
 static lv_font_t local[8]{};static bool setup=false;
 const lv_font_t* latin[]={&rio_google_sans_14,&rio_google_sans_16,&rio_google_sans_18,&rio_google_sans_20,&rio_google_sans_bold_26,&rio_google_sans_42,&rio_google_sans_bold_16};
 if(!setup){for(unsigned i=0;i<7;i++){local[i]=*latin[i];local[i].fallback=&rio_font_cjk;}setup=true;}
 switch(n){case 14:return &local[0];case 16:return &local[1];case 18:return &local[2];case 20:return &local[3];case 26:return &local[4];case 42:return &local[5];default:return &local[6];}
}
void plain(lv_obj_t* o,uint32_t c,int rad=0,lv_opa_t opa=LV_OPA_COVER){
 lv_obj_remove_style_all(o);lv_obj_set_style_bg_color(o,col(c),0);lv_obj_set_style_bg_opa(o,opa,0);
 lv_obj_set_style_radius(o,rad,0);lv_obj_set_style_pad_all(o,0,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
}
lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,uint32_t c=CARD,int rad=25){auto* o=lv_obj_create(p);plain(o,c,rad);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);return o;}
void border(lv_obj_t* o,uint32_t c,int w=1){lv_obj_set_style_border_color(o,col(c),0);lv_obj_set_style_border_width(o,w,0);}
lv_obj_t* label(lv_obj_t* p,const char* s,int x,int y,int w,int n=16,uint32_t c=TXT,lv_text_align_t a=LV_TEXT_ALIGN_CENTER,bool wrap=false){
 auto* t=lv_label_create(p);lv_obj_set_pos(t,x,y);lv_obj_set_width(t,w);lv_obj_set_style_text_font(t,font(n),0);lv_obj_set_style_text_color(t,col(c),0);lv_obj_set_style_text_align(t,a,0);lv_label_set_long_mode(t,wrap?LV_LABEL_LONG_WRAP:LV_LABEL_LONG_DOT);lv_label_set_text(t,rio_ui_i18n::caption(s?s:""));lv_obj_remove_flag(t,LV_OBJ_FLAG_CLICKABLE);return t;
}
void bind(View* v,lv_obj_t* o,int page,RioAction act=RIO_ACT_HOME,uint32_t value=0){
 if(v->used>=72)return;auto& b=v->bindings[v->used++];b={v,page,act,value,o};lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_event_cb(o,[](lv_event_t* e){const Binding b=*static_cast<Binding*>(lv_event_get_user_data(e));auto* v=b.v;if(b.screen>=0){if(v->depth<8)v->stack[v->depth++]=v->page;v->page=(Screen)b.screen;v->offset=0;if(v->page==Alerts){v->quiet_dirty=false;v->quiet_submitted=false;v->quiet_acked=false;}if(v->page==NewSchedule){v->schedule_dirty=false;v->schedule_days=127;v->schedule_submitted=false;}draw(v);}else if(b.screen==-3)edit(v,b.value);else if(v->cb.dispatch)v->cb.dispatch(b.action,b.value,v->cb.ctx);},LV_EVENT_CLICKED,&b);
}
lv_obj_t* button(View* v,lv_obj_t* p,const char* s,int x,int y,int w,int h,uint32_t c,int page=-2,RioAction act=RIO_ACT_HOME,uint32_t val=0){
 auto* o=box(p,x,y,w,h,c,h/2);label(o,s,4,(h-20)/2,w-8,16,c==CARD?TXT:BLACK);
 if(page!=-2)bind(v,o,page,act,val);return o;
}
void symbol(lv_obj_t* p,const char* s,int x,int y,int size,uint32_t c,uint32_t ink=BLACK){
 auto* o=box(p,x,y,size,size,c,size/2);auto* t=lv_label_create(o);lv_obj_set_style_text_font(t,&lv_font_montserrat_18,0);lv_obj_set_style_text_color(t,col(ink),0);lv_label_set_text(t,s);lv_obj_center(t);
}
lv_obj_t* row(View* v,const char* sym,const char* name,const char* sub,const char* right,int y,uint32_t c,int page=-2,RioAction act=RIO_ACT_HOME,uint32_t val=0){
 auto* o=box(v->root,60,y,346,52);border(o,0x23242A);
 symbol(o,sym,9,9,34,c);label(o,name,52,8,right&&*right?214:280,17,TXT,LV_TEXT_ALIGN_LEFT);label(o,sub,52,28,right&&*right?214:280,14,MUTE,LV_TEXT_ALIGN_LEFT);if(right&&*right)label(o,right,248,17,86,14,c,LV_TEXT_ALIGN_RIGHT);
 if(page!=-2)bind(v,o,page,act,val);return o;
}
void arc(lv_obj_t* p,int size,int width,int start,int end,uint32_t c){
 auto* a=lv_arc_create(p);lv_obj_remove_style_all(a);lv_obj_set_size(a,size,size);lv_obj_center(a);lv_arc_set_rotation(a,0);lv_arc_set_bg_angles(a,start,end);lv_obj_set_style_arc_width(a,width,LV_PART_MAIN);lv_obj_set_style_arc_color(a,col(c),LV_PART_MAIN);lv_obj_set_style_arc_rounded(a,true,LV_PART_MAIN);lv_obj_set_style_arc_opa(a,LV_OPA_TRANSP,LV_PART_INDICATOR);lv_obj_remove_flag(a,LV_OBJ_FLAG_CLICKABLE);lv_obj_remove_flag(a,LV_OBJ_FLAG_SCROLLABLE);
}
void ring(View* v,int start,int end,uint32_t c){arc(v->root,446,12,start,end,c);}
struct RingSeg {int start,end;uint32_t from,to;};
static constexpr RingSeg dashboard_segments[]={{305,357,0x374450,BLUE},{3,56,0x5D5140,GOLD},{65,115,0x39574C,GREEN},{124,176,0x36515C,CYAN},{183,235,0x504657,PURPLE}};
uint32_t mix(uint32_t a,uint32_t b,float f){uint32_t c=0;for(int k=0;k<24;k+=8)c|=uint32_t(std::lround(((a>>k)&255)*(1.f-f)+((b>>k)&255)*f))<<k;return c;}
void dashboard_rim(lv_event_t* e){
 auto* layer=lv_event_get_layer(e);lv_area_t a;lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_target(e)),&a);
 const int cx=a.x1+233,cy=a.y1+233,r=214;
 auto cap=[&](int angle,uint32_t c){float t=angle*3.14159265f/180;int x=cx+int(std::lround(r*cos(t))),y=cy+int(std::lround(r*sin(t)));lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.radius=8;d.bg_color=col(c);d.bg_opa=LV_OPA_COVER;lv_area_t q{x-8,y-8,x+8,y+8};lv_draw_rect(layer,&d,&q);};
 for(auto& seg:dashboard_segments){for(int deg=seg.start;deg<seg.end;deg+=2){lv_draw_arc_dsc_t d;lv_draw_arc_dsc_init(&d);d.center={cx,cy};d.radius=222;d.width=16;d.start_angle=deg;d.end_angle=std::min(deg+3,seg.end);d.color=col(mix(seg.from,seg.to,float(deg-seg.start)/(seg.end-seg.start)));d.opa=LV_OPA_COVER;lv_draw_arc(layer,&d);}cap(seg.start,seg.from);cap(seg.end,seg.to);}
}
void ring_art(View* v){auto* a=box(v->root,0,0,466,466,BLACK,0);lv_obj_set_style_bg_opa(a,LV_OPA_TRANSP,0);lv_obj_add_event_cb(a,dashboard_rim,LV_EVENT_DRAW_MAIN,nullptr);}

void seed(lv_obj_t* p,int x,int y,int px){
 const auto* src=rio_seed_image_src();auto* img=lv_image_create(p);lv_image_set_src(img,src);lv_image_set_pivot(img,0,0);const int scale=px*256/src->header.w;lv_image_set_scale(img,scale);lv_obj_set_pos(img,x,y);lv_obj_remove_flag(img,LV_OBJ_FLAG_CLICKABLE);
 // The source is the Seed body; the eyes are separate native shapes.
 for(int i=0;i<2;i++){int ew=std::max(3,px*7/100),eh=std::max(4,px*12/100);auto* eye=box(p,x+int(px*(i?0.67:0.45)),y+int(px*.52),ew,eh,0x171622,ew/2);lv_obj_set_style_bg_color(eye,lv_color_hex(0x171622),0);lv_obj_set_style_transform_rotation(eye,-95,0);}
}
void h(View* v,const char* title,const char* desc=""){label(v->root,title,93,54,280,20);if(*desc)label(v->root,desc,71,79,324,14,MUTE);}
void empty(View* v,const char* name,const char* explanation,const char* btn=nullptr,int destination=-2,RioAction act=RIO_ACT_CHAT,uint32_t val=0){
 label(v->root,name,65,166,336,26);label(v->root,explanation,74,210,318,16,MUTE,LV_TEXT_ALIGN_CENTER,true);if(btn)button(v,v->root,btn,132,305,202,45,BLUE,destination,act,val);
}
void footer(View* v,const char* s){label(v->root,s,90,384,286,14,DIM,LV_TEXT_ALIGN_CENTER,true);}
void header_back(View* v){
 if(v->page==Dashboard)return;auto* o=box(v->root,62,56,34,34,0x1B1C21,17);symbol(o,LV_SYMBOL_LEFT,0,0,34,0x1B1C21,TXT);
 lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(o,[](lv_event_t* e){auto* v=static_cast<View*>(lv_event_get_user_data(e));if(v->depth){v->page=v->stack[--v->depth];v->offset=0;draw(v);}else if(rio_agent_settings_shortcut(v->data)&&v->cb.dispatch)v->cb.dispatch(RIO_ACT_BACK,0,v->cb.ctx);},LV_EVENT_CLICKED,v);
}
const char* configured(View* v){return v->data.chat_model[0]?v->data.chat_model:"Default";}
const char* conn(RioConnectorStatus s){switch(s){case RIO_CONNECTOR_VERIFIED:return "Verified";case RIO_CONNECTOR_UNVERIFIED:return "Unverified";case RIO_CONNECTOR_REAUTHORIZE:return "Sign in";case RIO_CONNECTOR_NOT_CONFIGURED:return "Not set";case RIO_CONNECTOR_UNAVAILABLE:return "Unavailable";default:return "Unknown";}}
uint32_t conncolor(RioConnectorStatus s){switch(s){case RIO_CONNECTOR_VERIFIED:return GREEN;case RIO_CONNECTOR_REAUTHORIZE:case RIO_CONNECTOR_UNVERIFIED:return GOLD;case RIO_CONNECTOR_UNAVAILABLE:return RED;default:return MUTE;}}
void rim_glyph(lv_event_t* e){
 auto* layer=lv_event_get_layer(e);lv_area_t q;lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_target(e)),&q);int x=q.x1+16,y=q.y1+16;auto pg=(Screen)(uintptr_t)lv_event_get_user_data(e);
 auto c=col(pg==Models?BLUE:pg==Approvals?GOLD:pg==Usage?GREEN:pg==Gateway?CYAN:PURPLE);
 auto line=[&](int a,int b,int d,int f){lv_draw_line_dsc_t l;lv_draw_line_dsc_init(&l);l.color=c;l.width=1;l.opa=LV_OPA_COVER;l.round_start=l.round_end=true;l.p1={x+a,y+b};l.p2={x+d,y+f};lv_draw_line(layer,&l);};
 auto rect=[&](int a,int b,int d,int f){line(a,b,d,b);line(d,b,d,f);line(d,f,a,f);line(a,f,a,b);};
 if(pg==Models){rect(-5,-5,5,5);rect(-2,-2,2,2);for(int i=-3;i<=3;i+=3){line(i,-8,i,-5);line(i,5,i,8);line(-8,i,-5,i);line(5,i,8,i);}}
 else if(pg==Approvals){line(0,-8,7,-5);line(7,-5,6,2);line(6,2,0,8);line(0,8,-6,2);line(-6,2,-7,-5);line(-7,-5,0,-8);line(-3,0,-1,2);line(-1,2,3,-2);}
 else if(pg==Usage){line(-7,-7,-7,7);line(-7,7,7,7);line(-3,4,-3,-1);line(1,4,1,-5);line(5,4,5,0);}
 else if(pg==Gateway){rect(-7,-6,7,-1);rect(-7,1,7,6);line(-4,-4,-2,-4);line(-4,3,-2,3);}
 else {line(0,-6,-4,-7);line(-4,-7,-7,-3);line(-7,-3,-6,1);line(-6,1,-4,5);line(-4,5,0,7);line(0,7,4,5);line(4,5,6,1);line(6,1,7,-3);line(7,-3,4,-7);line(4,-7,0,-6);line(0,-6,0,7);line(-6,0,-3,0);line(3,0,6,0);}
}
void rim_target(View* v,int deg,const char*,uint32_t c,Screen pg){
 const float a=deg*3.14159265f/180;int x=int(233+214*cos(a))-16,y=int(233+214*sin(a))-16;auto* o=box(v->root,x,y,32,32,0x0C1014,16);border(o,c,2);lv_obj_add_event_cb(o,rim_glyph,LV_EVENT_DRAW_MAIN,(void*)(uintptr_t)pg);bind(v,o,pg);
}
void dashboard_data(View*v,rio_svg_native::View*scene,unsigned id){
 const auto&a=v->data.watch_services.agent;const auto&s=rio_svg_native::screens[id];
 auto dyn=[&](const char*semantic,const char*value,int x,int y,int w,uint32_t color){for(unsigned i=0;i<s.count;i++){auto&n=s.nodes[i];if(n.kind!=rio_svg_native::LABEL||!n.semantic||strcmp(n.semantic,semantic))continue;auto*o=rio_svg_native::node(scene,i);if(strcmp(lv_label_get_text(o),value))rio_svg_native::set_text_index(scene,i,value);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(o,col(color),0);lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);}};
 char model[32],usage[32],lat[24],mem[24];const char* configured=v->data.chat_model[0]?v->data.chat_model:a.model[0]?a.model:"Default";snprintf(model,sizeof model,"%s",strstr(configured,"Flash")?"Flash":strstr(configured,"Pro")?"Pro":configured);
 if(a.available)snprintf(usage,sizeof usage,"%u calls",a.provider_calls);else strcpy(usage,"--");
 if(a.latency_valid)snprintf(lat,sizeof lat,"%u ms",a.gateway_latency_ms);else strcpy(lat,"--");
 if(a.memory_available)snprintf(mem,sizeof mem,"%u",a.memory_count);else strcpy(mem,"--");
 dyn("All systems good",v->data.online?"Gateway connected":"Gateway offline",175,236,180,v->data.online?GREEN:RED);
 dyn("Flash",model,77,281,64,BLUE);dyn("Ask",v->data.approval_valid?"Review":"Ask",143,281,62,GOLD);dyn("12%",usage,207,281,63,GREEN);dyn("38 ms",lat,269,281,62,CYAN);dyn("128",mem,332,281,62,PURPLE);
 for(unsigned i=0;i<s.count;i++){auto&n=s.nodes[i];if(n.kind==rio_svg_native::LABEL&&n.slot&&!strcmp(n.slot,"time"))lv_obj_add_flag(rio_svg_native::node(scene,i),LV_OBJ_FLAG_HIDDEN);
  if(n.kind==rio_svg_native::ART&&((n.x==170&&n.y==232)||(n.x==177&&n.y==239))){auto*dot=rio_svg_native::node(scene,i);lv_obj_set_style_image_recolor(dot,col(v->data.online?GREEN:RED),0);lv_obj_set_style_image_recolor_opa(dot,LV_OPA_COVER,0);}}
}
bool source_dashboard(View*v){
 rio_svg_native::ReadAsset reader=nullptr;void*ctx=nullptr;if(!rio_svg_bridge::source(reader,ctx)||rio_theme::light())return false;
 auto id=rio_svg_native::find_screen("2-agent-settings/01-ai-hub");auto*scene=rio_svg_native::create(v->root,id,{reader,ctx,nullptr,nullptr,false});if(!scene)return false;
 if(rio_svg_native::failed_assets(scene)){rio_svg_native::destroy(scene);return false;}v->svg_scene=scene;dashboard_data(v,scene,id);
 auto hit=[&](int x,int y,int w,int h,Screen page){auto*o=box(v->root,x,y,w,h,BLACK,12);lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,0);bind(v,o,page);};
 hit(395,104,50,45,Models);hit(395,315,50,47,Approvals);hit(209,422,50,40,Usage);hit(25,315,50,47,Gateway);hit(25,104,50,45,Memory);
 hit(76,270,64,55,Models);hit(140,270,64,55,Approvals);hit(204,270,64,55,Usage);hit(268,270,64,55,Gateway);hit(332,270,64,55,Memory);
 // Source footer is a real entry to remaining settings.
 hit(135,336,195,64,More);label(v->root,"More settings",133,392,200,14,MUTE);
 return true;
}
void dashboard(View* v){
 if(source_dashboard(v))return;
 ring_art(v);
 rim_target(v,330,LV_SYMBOL_SETTINGS,BLUE,Models);rim_target(v,33,LV_SYMBOL_OK,GOLD,Approvals);rim_target(v,90,LV_SYMBOL_CHARGE,GREEN,Usage);rim_target(v,147,LV_SYMBOL_WIFI,CYAN,Gateway);rim_target(v,210,LV_SYMBOL_EYE_OPEN,PURPLE,Memory);
 seed(v->root,172,105,122);
 auto* dot=box(v->root,158,245,7,7,v->data.online?GREEN:RED,4);lv_obj_set_style_shadow_width(dot,8,0);lv_obj_set_style_shadow_color(dot,col(v->data.online?GREEN:RED),0);lv_obj_set_style_shadow_opa(dot,LV_OPA_60,0);
 label(v->root,v->data.online?"Gateway connected":"Gateway offline",173,238,200,14,v->data.online?GREEN:RED,LV_TEXT_ALIGN_LEFT);
 auto* strip=box(v->root,76,270,314,58,0x16171B,24);border(strip,0x282A32);
 // Keep the exact five reference categories in a single capsule; the true values remain unavailable where not reported.
 const char* model=v->data.chat_model[0]?(strstr(v->data.chat_model,"Flash")?"Flash":strstr(v->data.chat_model,"Pro")?"Pro":"Set"):"Default";
 const char* names[]={"Models","Review","Usage","Gateway","Memory"};
 const char* values[]={model,v->data.approval_valid?"Ask":"—","—",v->data.online?"On":"Off","—"};
 const uint32_t colors[]={BLUE,GOLD,GREEN,CYAN,PURPLE};const int routes[]={Models,Approvals,Usage,Gateway,Memory};
 for(int i=0;i<5;i++){auto* o=box(strip,2+i*62,0,62,58,BLACK,0);lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,0);label(o,values[i],0,9,62,17,colors[i]);label(o,names[i],0,31,62,14,MUTE);bind(v,o,routes[i]);}
 auto* more=box(v->root,138,333,190,42,BLACK,0);lv_obj_set_style_bg_opa(more,LV_OPA_TRANSP,0);label(more,"More settings",0,11,190,14,MUTE);bind(v,more,More);
 footer(v,"Tap a ring to open");
}
// Reuse the source's original bezel/optical elements only, never its example data.
// Interactive text, current state and controls remain native LVGL.
bool source_chrome(View*v,const char*id,bool(*keep)(const rio_svg_native::Node&)){
 rio_svg_native::ReadAsset reader=nullptr;void*ctx=nullptr;if(!rio_svg_bridge::source(reader,ctx)||rio_theme::light())return false;
 auto idx=rio_svg_native::find_screen(id);if(idx>=rio_svg_native::screen_count)return false;
 auto*scene=rio_svg_native::create(v->root,idx,{reader,ctx,nullptr,nullptr,false});if(!scene)return false;
 if(rio_svg_native::failed_assets(scene)){rio_svg_native::destroy(scene);return false;}
 v->svg_scene=scene;const auto&s=rio_svg_native::screens[idx];
 for(unsigned i=0;i<s.count;i++)if(!keep(s.nodes[i]))lv_obj_add_flag(rio_svg_native::node(scene,i),LV_OBJ_FLAG_HIDDEN);
 return true;
}
bool edge_art(const rio_svg_native::Node&n){return n.kind==rio_svg_native::ART&&(n.x<35||n.x+n.w>431)&&(n.w>80||n.h>100);}
bool source_permissions(View*v){
 if(!source_chrome(v,"2-agent-settings/06-approvals",[](const rio_svg_native::Node&n){return n.kind==rio_svg_native::ART&&n.x<100&&n.y>=103&&n.y<333;}))return false;
 const auto&a=v->data.watch_services.agent;label(v->root,"Approvals",90,56,286,20,TXT);label(v->root,"Auto · Ask · Off",76,85,314,14,DIM);
 const char*names[]={"Read","Write files","Run & build","Send for me"};
 const char*policy[]={a.available?(a.readonly_auto_count?"Some auto rules":"Ask"):"Not reported",a.available?"Ask":"Not reported",a.available?"Ask":"Not reported",a.available?"Ask if supported":"Not reported"};
 for(int i=0;i<4;i++){
   int y=103+i*60;label(v->root,names[i],100,y+9,155,17,TXT,LV_TEXT_ALIGN_LEFT);
   const bool automatic=i==0&&a.available&&a.readonly_auto_count;uint32_t c=automatic?GREEN:a.available?GOLD:MUTE;
   label(v->root,policy[i],100,y+26,155,14,c,LV_TEXT_ALIGN_LEFT);
   auto*track=box(v->root,257,y+22,127,5,0x2C2D32,3);
   if(a.available){int x=automatic?257:320;auto*knob=box(v->root,x-12,y+13,24,24,0xF1F1F4,12);border(knob,c,2);lv_obj_set_style_shadow_width(knob,9,0);lv_obj_set_style_shadow_color(knob,col(c),0);lv_obj_set_style_shadow_opa(knob,LV_OPA_40,0);}
 }
 char b[64];snprintf(b,sizeof b,"%u read-only auto rules · gateway policy",a.readonly_auto_count);
 label(v->root,a.available?b:"Gateway policy unavailable",70,343,326,14,DIM);
 button(v,v->root,v->data.approval_valid?"Review pending":"Open tasks",111,365,244,42,v->data.approval_valid?GOLD:BLUE,-1,v->data.approval_valid?RIO_ACT_APPROVAL_VIEW:RIO_ACT_TASKS,v->data.approval_valid?v->data.approval.id:0);
 return true;
}
void models(View*v){h(v,"Model");const auto&a=v->data.watch_services.agent;const char*m=v->data.chat_model[0]?v->data.chat_model:a.model[0]?a.model:"Gateway default";row(v,LV_SYMBOL_OK,m,a.provider_ready?"Provider configured":"Provider not configured","Details",87,TEAL,ModelDetail);row(v,LV_SYMBOL_SHUFFLE,"Auto routing","Local fast path + configured provider","View",151,BLUE,Routing);row(v,LV_SYMBOL_SETTINGS,"Custom endpoint",v->data.chat_base[0]?"Endpoint configured":"Configure via profile editor","Edit",215,PURPLE,-1,RIO_ACT_CHAT);row(v,LV_SYMBOL_REFRESH,"Gateway default","Reset custom model","Use",279,GOLD,-1,static_cast<RioAction>(165));footer(v,"Model connections are validated by gateway");}
void model_detail(View*v){const auto&a=v->data.watch_services.agent;if(!source_chrome(v,"2-agent-settings/03-model-detail",edge_art)){ring(v,115,235,a.provider_ready?0x527B67:0x554A4A);arc(v->root,446,12,280,55,LINE);}h(v,"Current model");symbol(v->root,LV_SYMBOL_CHARGE,205,111,56,TEAL);label(v->root,v->data.chat_model[0]?v->data.chat_model:a.model[0]?a.model:"Gateway default",75,182,316,26);
 label(v->root,a.provider_ready?"Configured · gateway":"Provider unavailable",65,215,336,14,MUTE);char b[32];snprintf(b,sizeof b,"%u calls",a.provider_calls);auto*o=box(v->root,84,249,145,58);label(o,a.available?b:"--",0,6,145,20);label(o,"Session",0,34,145,14,MUTE);o=box(v->root,237,249,145,58);snprintf(b,sizeof b,"%u ms",a.last_provider_ms);label(o,a.provider_calls?b:"--",0,6,145,20);label(o,"Last provider",0,34,145,14,MUTE);button(v,v->root,"Manage model",135,348,196,46,BLUE,-1,RIO_ACT_CHAT);}
void routing(View* v){if(!source_chrome(v,"2-agent-settings/04-model-routing",edge_art)){ring(v,190,259,0x6F7279);ring(v,280,349,0x91ADD5);ring(v,10,79,0x78A995);ring(v,100,169,0xB4706B);}h(v,"Auto routing");
 auto* core=box(v->root,167,166,132,132,CARD,66);border(core,0x819FAD,2);label(core,"Auto",0,49,132,26);label(core,"Not reported",0,82,132,14,MUTE);
 label(v->root,"Offline",73,114,100,16);label(v->root,"Chat",293,114,100,16,BLUE);label(v->root,"Docs",73,327,100,16,RED);label(v->root,"Code",293,327,100,16,TEAL);footer(v,"Routing policy is managed by the gateway");}
void gateway(View*v){h(v,"Gateway");const auto&a=v->data.watch_services.agent;char b[64];if(a.latency_valid)snprintf(b,sizeof b,"%u ms",a.gateway_latency_ms);else strcpy(b,"--");label(v->root,b,83,109,300,42);label(v->root,a.latency_valid?"Measured round trip":"Latency not yet reported",70,168,326,14,MUTE);label(v->root,v->data.online?"WATCH · GATEWAY":"GATEWAY OFFLINE",64,203,338,16,v->data.online?GREEN:RED);auto*o=box(v->root,91,249,284,42,CARD,21);label(o,v->data.watch_services.phone.connected?"Paired phone connected":"Phone not paired",6,10,272,14,MUTE);if(!v->data.online&&!v->data.demo)button(v,v->root,"Reconnect",118,311,230,48,BLUE,-1,RIO_ACT_RECONNECT);else button(v,v->root,"Connectors",118,311,230,48,BLUE,Connectors);ring(v,18,163,v->data.online?0x598C73:0x544140);footer(v,"Transport state · measured latency");}
void approvals(View* v){if(source_permissions(v))return;char policy[64];snprintf(policy,sizeof policy,"%u read-only auto rules · other actions ask",v->data.watch_services.agent.readonly_auto_count);h(v,"Approvals",v->data.watch_services.agent.available?policy:"Policy is managed by gateway");const char* names[]={"Read","Write files","Run & build","Send for me"};const char* icons[]={LV_SYMBOL_EYE_OPEN,LV_SYMBOL_EDIT,LV_SYMBOL_PLAY,LV_SYMBOL_RIGHT};for(int i=0;i<4;i++)row(v,icons[i],names[i],"Configured policy not reported","--",108+i*59,i==0?TEAL:GOLD);
 button(v,v->root,v->data.approval_valid?"Review pending":"Open tasks",111,351,244,46,v->data.approval_valid?GOLD:BLUE,-1,v->data.approval_valid?RIO_ACT_APPROVAL_VIEW:RIO_ACT_TASKS,v->data.approval_valid?v->data.approval.id:0);}
void memory(View*v){auto&a=v->data.watch_services.agent;if(!source_chrome(v,"2-agent-settings/07-memory-privacy",edge_art)){ring(v,190,260,0x9C87B3);ring(v,285,353,0x6FAD86);ring(v,10,85,0x7AC29D);ring(v,100,172,0xA96A61);}h(v,"Memory & privacy");char b[48];if(a.memory_available)snprintf(b,sizeof b,"%u",a.memory_count);else strcpy(b,"--");label(v->root,b,123,115,220,42);label(v->root,a.memory_available?"things stored on gateway":"Memory not reported",74,174,318,14,MUTE);auto*card=box(v->root,89,219,288,58);label(card,a.memory_rows?a.memory[0].key:"Memory lives on the gateway",8,10,272,16,TXT);label(card,a.memory_rows?a.memory[0].kind:"Tap to inspect metadata",8,34,272,14,MUTE);bind(v,card,Memories);button(v,v->root,"Learn",80,303,96,44,CARD,Learn);button(v,v->root,"Chats",185,303,96,44,CARD,History);button(v,v->root,"Privacy",290,303,96,44,CARD,Remember);footer(v,"Raw memory values stay on gateway");}
void usage(View*v){const auto&a=v->data.watch_services.agent;if(!source_chrome(v,"2-agent-settings/08-usage",edge_art)){ring(v,285,350,0x7699C6);ring(v,10,80,0x73A892);ring(v,100,172,0xA56560);ring(v,190,260,0xAD95CA);}h(v,"Usage");char b[48];if(a.available)snprintf(b,sizeof b,"%u",a.provider_calls);else strcpy(b,"--");label(v->root,b,112,126,242,42);label(v->root,"Provider calls · gateway session",75,183,316,16,MUTE);auto*o=box(v->root,95,228,276,91);snprintf(b,sizeof b,"%u",a.local_calls);label(o,a.available?b:"--",0,10,134,20,GREEN);label(o,"Local calls",0,36,134,14,MUTE);snprintf(b,sizeof b,"%u",a.reported_tokens);label(o,a.token_reports?b:"--",138,10,137,20,BLUE);label(o,"Reported tokens",138,36,137,14,MUTE);snprintf(b,sizeof b,"%u provider responses with usage",a.token_reports);label(o,a.available?b:"No data",4,65,268,14,DIM);footer(v,"No price or budget invented");}
int local_minute(int minute,int from,int to){return ((minute+to-from)%1440+1440)%1440;}
void alerts(View*v){h(v,"RIO alerts");const auto&a=v->data.watch_services.agent;if(!v->quiet_dirty){
 v->quiet_enabled=a.quiet_available&&a.quiet_enabled;v->quiet_start=a.quiet_available?a.quiet_start:1320;v->quiet_end=a.quiet_available?a.quiet_end:420;
 // Stored quiet hours carry their own UTC offset. The watch displays local
 // time, just as the schedule list does; toggling must not shift the window.
 if(a.quiet_available&&a.quiet_enabled&&v->data.civil_time_valid){v->quiet_start=local_minute(a.quiet_start,a.quiet_offset,v->data.utc_offset_minutes);v->quiet_end=local_minute(a.quiet_end,a.quiet_offset,v->data.utc_offset_minutes);}
}arc(v->root,439,10,200,340,0x484051);char b[60];snprintf(b,sizeof b,"%02d:%02d – %02d:%02d",v->quiet_start/60,v->quiet_start%60,v->quiet_end/60,v->quiet_end%60);auto*card=box(v->root,83,110,300,76);label(card,v->quiet_enabled?"Quiet hours · On":"Quiet hours · Off",9,9,282,16,BLUE);label(card,b,8,36,284,20,TXT);bind(v,card,-3,RIO_ACT_HOME,1);
 button(v,v->root,"Start +30m",84,196,144,42,CARD,-3,RIO_ACT_HOME,2);button(v,v->root,"End +30m",238,196,144,42,CARD,-3,RIO_ACT_HOME,3);
 const bool can_save=v->data.online&&v->data.civil_time_valid&&!v->data.profile_busy;
 button(v,v->root,"Save quiet hours",88,248,290,46,can_save?BLUE:CARD,can_save?-3:-2,RIO_ACT_HOME,4);
 button(v,v->root,v->data.dnd?"DND: On":"DND: Off",123,310,220,44,v->data.dnd?GREEN:CARD,-1,RIO_ACT_TOGGLE_DND);
 footer(v,!v->data.civil_time_valid?"Clock unavailable":!v->data.online?"Connect RIO gateway":v->data.profile_busy?"Saving…":v->data.chat_status[0]?v->data.chat_status:"DND local · quiet hours gateway");}
void personalization(View* v){if(!source_chrome(v,"2-agent-settings/10-personalize-dial",edge_art)){ring(v,280,351,BLUE);ring(v,10,80,0x554562);ring(v,100,170,0x466F64);ring(v,190,260,0x505054);}h(v,"Personalization");auto* center=box(v->root,119,105,228,225,CARD,112);border(center,LINE);seed(center,65,19,100);label(center,v->data.chat_style[0]?v->data.chat_style:"Default",16,126,196,26);button(v,center,"Change in chat",39,172,150,41,BLUE,-1,RIO_ACT_CHAT);
 button(v,v->root,"Voice",77,330,96,42,CARD,Voice);button(v,v->root,"Island",185,351,96,42,CARD,-1,RIO_ACT_ISLAND_SETTINGS);button(v,v->root,"Accent",293,330,96,42,CARD,-1,(RioAction)151);button(v,v->root,"Run setup",157,402,152,34,CARD,-1,(RioAction)162);}
void remember(View* v){h(v,"Memory privacy");symbol(v->root,LV_SYMBOL_WARNING,139,116,52,PURPLE);seed(v->root,274,103,76);label(v->root,"Remember my chats",60,187,346,26);label(v->root,"Memory permissions are managed on the gateway. No access has been granted here.",79,227,308,16,MUTE,LV_TEXT_ALIGN_CENTER,true);button(v,v->root,"Open chat",132,328,202,44,BLUE,-1,RIO_ACT_CHAT);footer(v,"No permission changes made");}
void memories(View*v){h(v,"Memory","Owner session metadata");const auto&a=v->data.watch_services.agent;if(!a.memory_available){empty(v,"Memory unavailable","Connect your gateway.", "Ask RIO",-1,RIO_ACT_CHAT);return;}if(!a.memory_rows){empty(v,"No memories yet","RIO will display stored memory keys here.","Ask RIO",-1,RIO_ACT_CHAT);return;}for(unsigned i=0;i<a.memory_rows;i++)row(v,LV_SYMBOL_DIRECTORY,a.memory[i].key,a.memory[i].kind,"",104+55*i,PURPLE);footer(v,"Values are kept on gateway");}
void connectors(View* v){h(v,"MCP & connectors","Read-only reported capability");const char* names[]={"GitHub","Gmail","Calendar","Drive","MCP servers"};const char* icons[]={LV_SYMBOL_DIRECTORY,LV_SYMBOL_ENVELOPE,LV_SYMBOL_BELL,LV_SYMBOL_SAVE,LV_SYMBOL_SETTINGS};for(int i=0;i<5;i++){auto s=v->data.online?v->data.watch_services.connectors[i]:RIO_CONNECTOR_UNAVAILABLE;row(v,icons[i],names[i],"Gateway connector",conn(s),106+55*i,conncolor(s));}footer(v,"Manage authorization on the gateway");}
void approval(View* v){h(v,"Tool approval");if(!v->data.approval_valid){empty(v,"No pending approval","Tool calls needing authorization will appear here.","Tasks",-1,RIO_ACT_TASKS);return;}auto* p=box(v->root,63,114,340,238,0x1A1711,40);border(p,0x5F4C36);symbol(p,LV_SYMBOL_WARNING,20,18,40,GOLD);label(p,v->data.approval.action,71,18,245,20,TXT,LV_TEXT_ALIGN_LEFT);label(p,v->data.approval.scope,20,74,300,16,MUTE,LV_TEXT_ALIGN_LEFT,true);button(v,p,"Review exact scope",30,166,280,46,GOLD,-1,RIO_ACT_APPROVAL_VIEW,v->data.approval.id);footer(v,"Review before sending any decision");}
void skills(View* v){h(v,"Skills");const auto& s=v->data.watch_services.skills;if(s.state!=RIO_SKILLS_CONFIGURED){empty(v,"Skills not reported","Configure skills on the gateway to see them here.","Ask RIO",-1,RIO_ACT_CHAT);return;}char summary[64];snprintf(summary,sizeof summary,"%u configured%s",s.count,s.truncated?"+":"");label(v->root,summary,90,80,286,14,MUTE);if(v->offset>=s.count)v->offset=0;unsigned n=std::min<unsigned>(s.count-v->offset,5);for(unsigned i=0;i<n;i++)row(v,LV_SYMBOL_SETTINGS,s.aliases[v->offset+i],"Configured","",108+55*i,TEAL);if(!n)label(v->root,"No configured skills",70,160,326,20);if(s.count>5){button(v,v->root,"Previous",92,390,135,32,CARD,-3,RIO_ACT_HOME,28);button(v,v->root,"Next",239,390,135,32,CARD,-3,RIO_ACT_HOME,29);}else button(v,v->root,"Learn about skills",119,390,228,32,CARD,Learn);}
void learn(View* v){h(v,"New skill");auto* p=box(v->root,64,110,338,235,CARD,39);border(p,0x4F455B);symbol(p,LV_SYMBOL_SETTINGS,23,21,42,PURPLE);label(p,"Learn a skill",76,22,240,20,TXT,LV_TEXT_ALIGN_LEFT);label(p,"No learned skill proposal is currently available. RIO will ask before storing a new skill.",22,84,294,16,MUTE,LV_TEXT_ALIGN_LEFT,true);button(v,p,"Ask RIO",27,169,284,45,BLUE,-1,RIO_ACT_CHAT);}
void scheduled(View*v){h(v,"Scheduled");const auto&a=v->data.watch_services.automations;const auto&d=v->data.watch_services.agent;if(!a.available){empty(v,"Not available","Connect gateway to see scheduled jobs.","Ask RIO",-1,RIO_ACT_CHAT);return;}char b[64];if(d.schedule_rows){for(unsigned i=0;i<d.schedule_rows;i++){auto&r=d.schedules[i];if(r.due>0&&v->data.civil_time_valid){int64_t m=(r.due+v->data.utc_offset_minutes*60LL)%86400/60;snprintf(b,sizeof b,"%02lld:%02lld",(long long)m/60,(long long)m%60);}else strcpy(b,r.enabled?"On":"Off");row(v,LV_SYMBOL_BELL,r.title,r.kind,b,105+57*i,r.enabled?GOLD:MUTE);}}else{snprintf(b,sizeof b,"%u schedules",a.schedules);row(v,LV_SYMBOL_BELL,b,"Configured jobs","",120,GOLD);snprintf(b,sizeof b,"%u hooks",a.hooks);row(v,LV_SYMBOL_SETTINGS,b,"Event-triggered","",182,TEAL);snprintf(b,sizeof b,"%u pending",a.pending);row(v,LV_SYMBOL_LOOP,b,"Pending operations","",244,BLUE);}button(v,v->root,"New schedule",127,342,212,46,BLUE,NewSchedule);footer(v,"New jobs require owner confirmation");}
void new_schedule(View*v){h(v,"New reminder");if(!v->schedule_dirty){v->schedule_min=v->data.civil_time_valid?int((v->data.utc_seconds/60+v->data.utc_offset_minutes+5)%1440):480;v->schedule_title=0;v->schedule_days=127;}
 const char*titles[]={"Daily reminder","Morning reminder","Study reminder"};char b[32];snprintf(b,sizeof b,"%02d:%02d",v->schedule_min/60,v->schedule_min%60);
 button(v,v->root,titles[v->schedule_title],95,103,276,40,CARD,-3,RIO_ACT_HOME,14);
 label(v->root,b,116,160,234,42,TXT);button(v,v->root,"-5",77,169,55,40,CARD,-3,RIO_ACT_HOME,10);button(v,v->root,"+5",334,169,55,40,CARD,-3,RIO_ACT_HOME,11);
 button(v,v->root,"+1 hour",153,220,160,34,CARD,-3,RIO_ACT_HOME,12);
 const char*days[]={"M","T","W","T","F","S","S"};
 for(unsigned i=0;i<7;i++)button(v,v->root,days[i],71+47*i,274,41,41,(v->schedule_days&(1<<i))?BLUE:CARD,-3,RIO_ACT_HOME,20+i);
 label(v->root,v->schedule_days==127?"Every day":v->schedule_days?"Selected weekdays":"Choose at least one day",80,319,306,14,MUTE);
 button(v,v->root,"Cancel",93,350,135,45,CARD,-3,RIO_ACT_HOME,27);
 const bool saving=v->schedule_submitted||v->data.profile_busy;
 const bool can_save=v->schedule_days&&!saving&&v->data.online&&v->data.civil_time_valid;
 button(v,v->root,saving?"Saving…":v->schedule_days==127?"Save daily":"Save",238,350,135,45,can_save?BLUE:CARD,can_save?-3:-2,RIO_ACT_HOME,13);
 label(v->root,!v->data.civil_time_valid?"Clock unavailable":!v->data.online?"Connect RIO gateway":v->data.profile_busy?"Saving…":v->data.chat_status[0]?v->data.chat_status:"Reminder on the island",90,407,286,14,DIM);
}

void history(View* v){h(v,"History","Current watch conversation only");const auto& m=v->data;if(!m.chat_count){empty(v,"No messages","Previous sessions are not available on the watch.","Open chat",-1,RIO_ACT_CHAT);return;}unsigned n=std::min<unsigned>(m.chat_count,4);for(unsigned i=0;i<n;i++){const auto& msg=m.chat[m.chat_count-1-i];row(v,msg.role==RIO_CHAT_USER?LV_SYMBOL_EDIT:LV_SYMBOL_DIRECTORY,msg.role==RIO_CHAT_USER?"You":"RIO",msg.text,"",110+60*i,msg.role==RIO_CHAT_USER?BLUE:TEAL,Recap);}footer(v,"Open the current session for full messages");}
void recap(View* v){h(v,"Conversation");auto* p=box(v->root,63,112,340,235,CARD,40);border(p,0x41574D);char s[96];snprintf(s,sizeof s,"%u messages · %u tasks",v->data.chat_count,v->data.task_count);label(p,s,12,20,316,20);const char* msg=v->data.chat_count?v->data.chat[v->data.chat_count-1].text:"No messages in this session";auto* body=label(p,msg,20,65,300,16,MUTE,LV_TEXT_ALIGN_LEFT,true);lv_obj_set_height(body,96);button(v,p,"Continue chat",25,169,290,45,BLUE,-1,RIO_ACT_CHAT);}
void more(View* v){h(v,"RIO settings");row(v,LV_SYMBOL_SETTINGS,"Personalization","Persona, voice and appearance","",104,PURPLE,Personalization);row(v,LV_SYMBOL_BELL,"Alerts","Quiet hours and DND","",160,GOLD,Alerts);row(v,LV_SYMBOL_WIFI,"MCP & connectors","Gateway capabilities","",216,CYAN,Connectors);row(v,LV_SYMBOL_LIST,"Skills & schedules","Automation and job controls","",272,TEAL,Skills);button(v,v->root,"Schedules",75,334,153,42,CARD,Scheduled);button(v,v->root,"Watch settings",236,334,155,42,CARD,-1,(RioAction)151);footer(v,"Agent settings · Watch settings");}
void voice(View*v){h(v,"Voice");const auto&a=v->data.watch_services.agent;row(v,LV_SYMBOL_AUDIO,a.voice[0]?a.voice:"Gateway default","Active configured TTS voice","",130,BLUE);button(v,v->root,"Personalize voice",122,245,222,48,BLUE,-1,RIO_ACT_OPEN_ONBOARDING);footer(v,"Hold BOOT or mic to speak");}
void edit(View*v,unsigned op){char wire[180];switch(op){
 case 1:v->quiet_enabled=!v->quiet_enabled;v->quiet_dirty=true;break;
 case 2:v->quiet_start=(v->quiet_start+30)%1440;v->quiet_dirty=true;break;
 case 3:v->quiet_end=(v->quiet_end+30)%1440;v->quiet_dirty=true;break;
 case 4:if(!v->data.online||!v->data.civil_time_valid||v->data.profile_busy)return;snprintf(wire,sizeof wire,"action\nquiet\n%d\n%d\n%d\n%d\nconfirm",int(v->quiet_enabled),v->quiet_start,v->quiet_end,int(v->data.utc_offset_minutes));
  if(rio_app_profile(wire)){
   // Keep the edited draft visible until the actual gateway receipt and
   // authoritative snapshot agree. A failed save or newer edit must survive.
   v->quiet_dirty=true;v->quiet_submitted=rio_app_model()->profile_busy;v->quiet_acked=false;
   v->quiet_sent_enabled=v->quiet_enabled;v->quiet_sent_start=v->quiet_start;v->quiet_sent_end=v->quiet_end;v->quiet_sent_offset=v->data.utc_offset_minutes;v->quiet_sent_epoch=v->data.service_epoch;
  }break;
 case 10:v->schedule_min=(v->schedule_min+1435)%1440;v->schedule_dirty=true;break;
 case 11:v->schedule_min=(v->schedule_min+5)%1440;v->schedule_dirty=true;break;
 case 12:v->schedule_min=(v->schedule_min+60)%1440;v->schedule_dirty=true;break;
 case 14:v->schedule_title=(v->schedule_title+1)%3;v->schedule_dirty=true;break;
 case 13:{const char*titles[]={"Daily reminder","Morning reminder","Study reminder"};if(!v->schedule_days||v->schedule_submitted||!v->data.online||!v->data.civil_time_valid||v->data.profile_busy)return;if(v->schedule_days==127)snprintf(wire,sizeof wire,"action\ndaily_reminder\n%d\n%d\n%s\nconfirm",v->schedule_min,int(v->data.utc_offset_minutes),titles[v->schedule_title]);else snprintf(wire,sizeof wire,"action\nweekly_reminder\n%d\n%d\n%s\n%u\nconfirm",v->schedule_min,int(v->data.utc_offset_minutes),titles[v->schedule_title],v->schedule_days);
  if(rio_app_profile(wire)){
   v->schedule_dirty=true;v->schedule_submitted=rio_app_model()->profile_busy;
   v->schedule_sent_min=v->schedule_min;v->schedule_sent_title=v->schedule_title;v->schedule_sent_days=v->schedule_days;v->schedule_sent_offset=v->data.utc_offset_minutes;v->schedule_sent_epoch=v->data.service_epoch;
  }break;}
 case 20:case 21:case 22:case 23:case 24:case 25:case 26:v->schedule_days^=uint8_t(1u<<(op-20));v->schedule_dirty=true;break;
 case 28:if(v->offset>=5)v->offset-=5;break;case 29:if(v->offset+5<v->data.watch_services.skills.count)v->offset+=5;break;
 case 27:if(v->depth)v->page=v->stack[--v->depth];v->schedule_dirty=false;v->schedule_submitted=false;break;
 default:return;}draw(v);}
void draw(View* v){
 lv_obj_clean(v->root);v->svg_scene=nullptr;v->used=0;v->selected=0;v->crown_focus=false;
 switch(v->page){case Dashboard:dashboard(v);break;case Models:models(v);break;case ModelDetail:model_detail(v);break;case Routing:routing(v);break;case Gateway:gateway(v);break;case Approvals:approvals(v);break;case Memory:memory(v);break;case Usage:usage(v);break;case Alerts:alerts(v);break;case Personalization:personalization(v);break;case Remember:remember(v);break;case Memories:memories(v);break;case Connectors:connectors(v);break;case ToolApproval:approval(v);break;case Skills:skills(v);break;case Learn:learn(v);break;case Scheduled:scheduled(v);break;case NewSchedule:new_schedule(v);break;case History:history(v);break;case Recap:recap(v);break;case More:more(v);break;case Voice:voice(v);break;}
 v->clock=label(v->root,v->data.time[0]?v->data.time:"--:--",158,21,150,20,TXT);header_back(v);
}
void reconcile_quiet(View* v,const RioModel& m){
 if(!v->quiet_submitted)return;
 if(!m.online||m.service_epoch!=v->quiet_sent_epoch){v->quiet_submitted=v->quiet_acked=false;return;}
 if(m.profile_busy)return;
 if(!v->quiet_acked){
  if(strcmp(m.chat_status,"Saved on gateway")){v->quiet_submitted=false;return;}
  v->quiet_acked=true;
 }
 const auto& a=m.watch_services.agent;
 if(a.quiet_available&&a.quiet_enabled==v->quiet_sent_enabled&&a.quiet_start==v->quiet_sent_start&&a.quiet_end==v->quiet_sent_end&&a.quiet_offset==v->quiet_sent_offset){
  if(v->quiet_enabled==v->quiet_sent_enabled&&v->quiet_start==v->quiet_sent_start&&v->quiet_end==v->quiet_sent_end)v->quiet_dirty=false;
  v->quiet_submitted=v->quiet_acked=false;
 }
}
bool reconcile_schedule(View* v,const RioModel& m){
 if(!v->schedule_submitted)return false;
 if(!m.online||m.service_epoch!=v->schedule_sent_epoch){v->schedule_submitted=false;return true;}
 if(m.profile_busy)return false;
 v->schedule_submitted=false;
 // A confirmed create has a side effect, unlike editing an existing setting.
 // Leave the unchanged form after success so an accidental second tap cannot
 // send a fresh request ID. Preserve edits made while the first save was busy.
 if(v->page==NewSchedule&&!strcmp(m.chat_status,"Saved on gateway")&&
    v->schedule_min==v->schedule_sent_min&&v->schedule_title==v->schedule_sent_title&&v->schedule_days==v->schedule_sent_days&&m.civil_time_valid&&m.utc_offset_minutes==v->schedule_sent_offset){
  v->page=v->depth?v->stack[--v->depth]:Scheduled;v->offset=0;v->schedule_dirty=false;
 }
 return true;
}
bool changes(const RioModel& a,const RioModel& b){
 return a.online!=b.online||a.civil_time_valid!=b.civil_time_valid||a.utc_offset_minutes!=b.utc_offset_minutes||a.dnd!=b.dnd||a.demo!=b.demo||a.approval_valid!=b.approval_valid||a.approval.id!=b.approval.id||
 a.chat_count!=b.chat_count||a.chat_turn!=b.chat_turn||a.profile_busy!=b.profile_busy||strcmp(a.chat_status,b.chat_status)||a.task_count!=b.task_count||strcmp(a.chat_model,b.chat_model)||strcmp(a.chat_style,b.chat_style)||strcmp(a.chat_base,b.chat_base)||a.watch_services_seq!=b.watch_services_seq;
}
}
extern "C" lv_obj_t* rio_agent_settings_create(lv_obj_t* parent,const RioModel* m,RioCallbacks cb){
 auto* root=lv_obj_create(parent);plain(root,BLACK);lv_obj_set_size(root,RIO_W,RIO_H);lv_obj_set_pos(root,0,0);auto* v=new(std::nothrow) View;if(!v)return root;v->root=root;v->data=*m;v->cb=cb;if(rio_agent_settings_shortcut(*m))v->page=m->app==RIO_APP_CONNECTORS?Connectors:m->app==RIO_APP_SKILLS?Skills:Scheduled;lv_obj_set_user_data(root,v);lv_obj_add_event_cb(root,[](lv_event_t* e){delete static_cast<View*>(lv_event_get_user_data(e));},LV_EVENT_DELETE,v);draw(v);return root;
}
extern "C" void rio_agent_settings_refresh(lv_obj_t* root,const RioModel* m){if(!root||!m)return;auto* v=static_cast<View*>(lv_obj_get_user_data(root));if(!v)return;bool redraw=changes(v->data,*m);reconcile_quiet(v,*m);redraw=reconcile_schedule(v,*m)||redraw;v->data=*m;if(v->page==Dashboard&&v->svg_scene){dashboard_data(v,v->svg_scene,rio_svg_native::find_screen("2-agent-settings/01-ai-hub"));if(v->clock)lv_label_set_text(v->clock,m->time[0]?m->time:"--:--");}else if(redraw)draw(v);else if(v->clock)lv_label_set_text(v->clock,m->time[0]?m->time:"--:--");}
extern "C" bool rio_agent_settings_back(lv_obj_t* root){if(!root)return false;auto* v=static_cast<View*>(lv_obj_get_user_data(root));if(!v||!v->depth)return false;if(v->page==NewSchedule)v->schedule_submitted=false;v->page=v->stack[--v->depth];v->offset=0;draw(v);return true;}

extern "C" bool rio_agent_settings_turn(lv_obj_t* root,int delta){
 if(!root||!delta)return false;auto* v=static_cast<View*>(lv_obj_get_user_data(root));if(!v||!v->used)return false;
 if(v->crown_focus)lv_obj_set_style_outline_width(v->bindings[v->selected].obj,0,0);
 int n=int(v->used);int old=v->crown_focus?int(v->selected):(delta>0?-1:0);v->selected=unsigned((old+delta%n+n)%n);v->crown_focus=true;
 auto* o=v->bindings[v->selected].obj;lv_obj_set_style_outline_color(o,col(BLUE),0);lv_obj_set_style_outline_width(o,2,0);lv_obj_set_style_outline_pad(o,2,0);return true;
}
extern "C" bool rio_agent_settings_click(lv_obj_t* root){
 if(!root)return false;auto* v=static_cast<View*>(lv_obj_get_user_data(root));if(!v||!v->used||!v->crown_focus)return false;auto* o=v->bindings[v->selected].obj;lv_obj_send_event(o,LV_EVENT_CLICKED,nullptr);return true;
}
