#include "rio_onboarding_visual.h"
#include "rio_theme.h"
#include "rio_svg_bridge.h"
#include "rio_svg_native.h"
#include "../assets/rio_font_cjk.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <initializer_list>

LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_42)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)

namespace {
constexpr int N=13, W=466;
constexpr uint32_t INK=0xE7E7ED, SUB=0xA4A5B1, CARD=0x191A20, LINE=0x2A2D36;
constexpr uint32_t MINT=0xA4E7C2, GOLD=0xFFD39C, LILAC=0xD6B8F8, BLUE=0xA8C7FA;
enum Pg { HELLO, LANGUAGE, NAME, PHONE, GATEWAY, COMPUTER, PERSONA, TONE, ACCENT, MODEL, VOICE_TEST, GESTURES, DONE, CUSTOM, VOICE, WAKE };
enum Control { NEXT=1, BACK, CLOSE, CUSTOMIZE, ACCENT_SAVE, OPEN_VOICE, OPEN_WAKE, OPEN_PERSONA, OPEN_ACCENT, CHOICE=100 };
struct State {
 lv_obj_t *root{}, *clock{};
 RioCallbacks cb{};
 int page=HELLO,lang=0,name=0,persona=1,tone=1,voice_choice=0,accent=0,applied_accent=0;
 bool custom=false, profile_saved=false, online=false, phone=false, demo=false, persisted=false, storage_error=false;
 char time[12] = {}, current_model[96] = {};
};
const char* persona_names[]={"Personal assistant","Engineer","Study coach"};
const char* persona_desc[]={"Short answers","Shows steps","Kind replies"};
const char* tones[]={"Concise","Direct","Warm"};
const char* tone_desc[]={"Done! Your report is ready.","Your report is ready.","Ta-da, report ready!"};
const char* accent_names[]={"Blue","Mint","Lilac","Rose","Peach","Cyan"};
const uint32_t swatches[]={BLUE,0x8DE1C1,0xCDB5FF,0xFFAFCA,0xFFBE83,0x88E0F1};
static uint32_t accent(State*s){return swatches[s->accent];}
static lv_color_t col(uint32_t c){return lv_color_hex(c);}
static lv_obj_t* rect(lv_obj_t*p,int x,int y,int w,int h,uint32_t c,int radius=0,lv_opa_t opa=LV_OPA_COVER){
 auto*o=lv_obj_create(p);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
 lv_obj_set_style_bg_color(o,col(c),0);lv_obj_set_style_bg_opa(o,opa,0);lv_obj_set_style_radius(o,radius,0);
 lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));return o;
}
static const lv_font_t* cjk(){
 static lv_font_t f=rio_google_sans_20;f.fallback=&rio_font_cjk;return &f;
}
static lv_obj_t* text(lv_obj_t*p,int x,int y,int w,const char*str,const lv_font_t*f,uint32_t c=INK,lv_text_align_t align=LV_TEXT_ALIGN_CENTER){
 auto*o=lv_label_create(p);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);
 lv_obj_set_style_text_font(o,f,0);lv_obj_set_style_text_color(o,col(c),0);lv_obj_set_style_text_align(o,align,0);
 lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_label_set_text(o,str);return o;
}
static void border(lv_obj_t*o,uint32_t c,int width=1){lv_obj_set_style_border_width(o,width,0);lv_obj_set_style_border_color(o,col(c),0);lv_obj_set_style_border_opa(o,LV_OPA_COVER,0);}
static void shadow(lv_obj_t*o,uint32_t c,int width=12,lv_opa_t opa=LV_OPA_30){lv_obj_set_style_shadow_color(o,col(c),0);lv_obj_set_style_shadow_opa(o,opa,0);lv_obj_set_style_shadow_width(o,width,0);}
static void render(State*);
static void control(State*,int);
static void tap(lv_event_t*e){
 auto*o=(lv_obj_t*)lv_event_get_current_target(e);auto*s=(State*)lv_obj_get_user_data(o);
 control(s,(int)(intptr_t)lv_event_get_user_data(e));
}
static void clickable(State*s,lv_obj_t*o,int action){
 lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_user_data(o,s);
 lv_obj_add_event_cb(o,tap,LV_EVENT_CLICKED,(void*)(intptr_t)action);
}
static lv_obj_t* button(State*s,int x,int y,int w,int h,const char*str,int act,bool primary=false){
 auto*o=rect(s->root,x,y,w,h,primary?accent(s):CARD,h/2);auto*t=text(o,0,0,w,str,&rio_google_sans_bold_16,primary?0x102238:INK);
 lv_obj_center(t);clickable(s,o,act);return o;
}
static void headline(State*s,const char*title,const char*sub=nullptr,int y=64){
 text(s->root,56,y,354,title,&rio_google_sans_20);
 if(sub)text(s->root,62,y+28,342,sub,&rio_google_sans_14,SUB);
}
static void progress(State*s){
 if(s->custom||s->page==HELLO||s->page>=CUSTOM)return;
 constexpr int count=12;
 for(int i=0;i<count;i++){
  unsigned a=(270+i*30+4)%360,b=(270+i*30+26)%360;
  auto*o=lv_arc_create(s->root);lv_obj_remove_style_all(o);lv_obj_set_size(o,444,444);lv_obj_set_pos(o,11,11);
  lv_arc_set_bg_angles(o,a,b);lv_obj_remove_style(o,nullptr,LV_PART_KNOB);
  lv_obj_set_style_arc_width(o,5,LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(o,true,LV_PART_MAIN);
  lv_obj_set_style_arc_color(o,col(i<s->page?accent(s):0x24262B),LV_PART_MAIN);
  lv_obj_set_style_arc_opa(o,LV_OPA_COVER,LV_PART_MAIN);
  lv_obj_set_style_arc_opa(o,LV_OPA_TRANSP,LV_PART_INDICATOR);
  lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
  if(i==s->page-1){lv_obj_set_style_shadow_color(o,col(accent(s)),LV_PART_MAIN);}
 }
}
static void seed(State*s,int x,int y,int sz,bool glow=false){
 // Original antialiased Seed texture: image centered under overlay eyes.
 if(glow){
  auto*o=rect(s->root,x+(sz-116)/2,y+(sz-116)/2,116,116,0x14151F,LV_RADIUS_CIRCLE);
  shadow(o,accent(s),31,LV_OPA_30);
 }
 auto*o=lv_image_create(s->root);lv_image_set_src(o,rio_seed_image_src());
 lv_image_set_scale(o,(unsigned)(sz*256/218));lv_obj_set_pos(o,x+(sz-218)/2,y+(sz-215)/2);
 lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
 int ew=(int)(sz*.052f);if(ew<3)ew=3;int eh=(int)(sz*.10f);if(eh<5)eh=5;
 rect(s->root,x+sz*49/100-ew/2,y+sz*57/100,ew,eh,0x171622,ew/2);
 rect(s->root,x+sz*70/100-ew/2,y+sz*57/100,ew,eh,0x171622,ew/2);
}
static void nav(State*s,const char*next="Next",bool skip=false){
 button(s,94,360,104,44,s->custom?"Cancel":"Back",BACK);
 button(s,212,360,160,44,next,NEXT,true);
 if(skip)text(s->root,62,332,342,"Skip if you're not using this yet",&rio_google_sans_14,SUB);
}
static void microphone(lv_obj_t*p,int d,uint32_t c){
 int u=d/2;auto*body=rect(p,u-5,u-12,10,19,0,5,LV_OPA_TRANSP);border(body,c,2);
 auto*a=lv_arc_create(p);lv_obj_remove_style_all(a);lv_obj_set_size(a,20,20);lv_obj_set_pos(a,u-10,u-5);
 lv_arc_set_bg_angles(a,0,180);lv_obj_remove_style(a,nullptr,LV_PART_KNOB);
 lv_obj_set_style_arc_width(a,2,LV_PART_MAIN);lv_obj_set_style_arc_rounded(a,true,LV_PART_MAIN);lv_obj_set_style_arc_color(a,col(c),LV_PART_MAIN);
 lv_obj_set_style_arc_opa(a,LV_OPA_COVER,LV_PART_MAIN);lv_obj_set_style_arc_opa(a,LV_OPA_TRANSP,LV_PART_INDICATOR);
 lv_obj_remove_flag(a,(lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
 rect(p,u-1,u+12,2,4,c,1);
}
static void card(State*s,int y,int h,const char*title,const char*sub,const char*icon,uint32_t color,int act=-1,bool selected=false){
 auto*o=rect(s->root,75,y,316,h,CARD,h/2);if(selected)border(o,accent(s),1);
 int d=h-12;if(d>42)d=42;
 if(icon){
  auto*g=rect(o,8,(h-d)/2,d,d,color,d/2);
  if(!strcmp(icon,LV_SYMBOL_AUDIO))microphone(g,d,0x132334);else {auto*z=text(g,0,0,d,icon,&lv_font_montserrat_18,0x132334);lv_obj_center(z);}
 }
 int left=icon?60:17, w=316-left-30;
 auto*heading=text(o,left,sub?9:(h-20)/2,w,title,&rio_google_sans_bold_16,INK,LV_TEXT_ALIGN_LEFT);
 lv_obj_set_height(heading,22);lv_label_set_long_mode(heading,LV_LABEL_LONG_DOT);
 if(sub){auto*detail=text(o,left,29,w,sub,&rio_google_sans_14,SUB,LV_TEXT_ALIGN_LEFT);lv_obj_set_height(detail,20);lv_label_set_long_mode(detail,LV_LABEL_LONG_DOT);}
 if(selected)text(o,282,(h-16)/2,24,LV_SYMBOL_OK,&lv_font_montserrat_16,accent(s));
 if(act!=-1)clickable(s,o,act);
}
static void language(State*s){
 seed(s,196,63,74);headline(s,"Which language?",nullptr,145);
 const char* langs[]={"中文","English","日本語"}; const char* local[]={"CN","US","JP"};
 for(int i=0;i<3;i++){
  auto*o=rect(s->root,98,180+i*47,270,41,CARD,21);
  if(s->lang==i)border(o,accent(s),2);
  text(o,15,10,180,langs[i],cjk(),INK,LV_TEXT_ALIGN_LEFT);
  text(o,206,13,43,local[i],&rio_google_sans_14,s->lang==i?accent(s):SUB,LV_TEXT_ALIGN_RIGHT);
  clickable(s,o,CHOICE+i);
 }
 text(s->root,60,326,346,"Saved locally · synced to RIO when connected",&rio_google_sans_14,SUB);
 nav(s);
}
static void name(State*s){
 seed(s,196,63,74);headline(s,"What should I call you?",nullptr,150);
 const char* names[]={"Qi","Qi Gai","Friend"};
 for(int i=0;i<3;i++){
  auto*o=button(s,83+i*103,191,96,43,names[i],CHOICE+i,s->name==i);
  if(s->name==i)border(o,accent(s));
 }
 char b[80];snprintf(b,sizeof b,"Nice to meet you, %s.",names[s->name]);
 text(s->root,70,262,326,b,&rio_google_sans_20,accent(s));
 text(s->root,80,301,306,"Local preview only. Edit your agent profile on the gateway.",&rio_google_sans_14,SUB);
 nav(s);
}
static void node(State*s,int x,int y,const char*symbol,const char*title,bool ready){
 auto*o=rect(s->root,x,y,58,58,0x151920,29);border(o,ready?MINT:0x435166,1);
 uint32_t c=ready?MINT:BLUE;
 if(!strcmp(title,"Phone")||!strcmp(title,"Watch")) {
  bool watch=!strcmp(title,"Watch");int w=watch?23:16,h=watch?23:27;
  auto*d=rect(o,29-w/2,29-h/2,w,h,0,watch?6:4,LV_OPA_TRANSP);border(d,c,2);
  if(watch){rect(o,25,12,8,4,c,1);rect(o,25,50-8,8,4,c,1);}
  else rect(o,26,38,6,2,c,1);
 }else if(!strcmp(title,"Desktop")){
  auto*d=rect(o,16,18,26,19,0,3,LV_OPA_TRANSP);border(d,c,2);
  rect(o,28,37,2,6,c,1);rect(o,23,43,12,2,c,1);
 }else {auto*t=text(o,0,0,58,symbol,&lv_font_montserrat_24,c);lv_obj_center(t);}
 text(s->root,x-21,y+63,100,title,&rio_google_sans_14,SUB);
}
static void pair(State*s){
 headline(s,"Pair your phone");
 node(s,121,129,LV_SYMBOL_BLUETOOTH,"Phone",s->phone);
 seed(s,246,128,85);
 rect(s->root,191,153,43,2,s->phone?MINT:0x44454D,1);
 text(s->root,60,231,346,s->demo?"Demo mode · no verified phone":s->phone?"Phone connected":"No phone connected",&rio_google_sans_20,s->phone&&!s->demo?MINT:INK);
 text(s->root,77,268,312,"Pair in RiOS Companion. The watch does not generate a pairing code here.",&rio_google_sans_16,SUB);
 nav(s,s->phone&&!s->demo?"Next":"Later",true);
}
static void gateway(State*s){
 headline(s,"Connect your gateway");
 node(s,87,166,LV_SYMBOL_BLUETOOTH,"Watch",!s->demo&&s->online);
 node(s,204,109,LV_SYMBOL_WIFI,"Wi-Fi",!s->demo&&s->online);
 node(s,321,166,LV_SYMBOL_SETTINGS,"Gateway",!s->demo&&s->online);
 text(s->root,64,261,338,s->demo?"Demo gateway":s->online?"Connected":"Gateway offline",&rio_google_sans_20,s->online&&!s->demo?MINT:GOLD);
 text(s->root,74,294,318,s->online&&!s->demo?"Connection reported by your watch.":"Set the gateway address in your RiOS configuration.",&rio_google_sans_14,SUB);
 nav(s,s->online&&!s->demo?"Next":"Later");
}
static void computer(State*s){
 headline(s,"Link your computer");
 node(s,111,125,LV_SYMBOL_BLUETOOTH,"Watch",false);node(s,297,125,LV_SYMBOL_SETTINGS,"Desktop",false);
 for(int i=0;i<9;i++)rect(s->root,177+i*13,153,6,3,LILAC,1);
 seed(s,205,212,56);
 text(s->root,65,280,336,"Open RiOS Desktop / gateway",&rio_google_sans_20);
 text(s->root,75,310,316,"Linking requires authorized desktop access.",&rio_google_sans_14,SUB);
 nav(s,"Later");
}
static void personas(State*s){
 headline(s,"How should I work?","Preview the response style");
 for(int i=0;i<3;i++){
  const int x=79+i*104,y=146+(i==s->persona?0:12);
  auto*o=rect(s->root,x,y,100,144,0x14151B,23);
  border(o,i==s->persona?accent(s):LINE,i==s->persona?2:1);
  seed(s,x+25,y+13,50);
  text(s->root,x+4,y+79,92,persona_names[i],&rio_google_sans_bold_16);
  text(s->root,x+2,y+104,96,persona_desc[i],&rio_google_sans_14,SUB);
  clickable(s,o,CHOICE+i);
 }
 text(s->root,70,317,326,"Configure the active style on your gateway.",&rio_google_sans_14,SUB);nav(s,s->custom?"Done":"Next");
}
static void tone(State*s){
 headline(s,"What tone?","Preview text, not a voice sample");
 for(int i=0;i<3;i++)card(s,127+61*i,53,tones[i],tone_desc[i],nullptr,accent(s),CHOICE+i,s->tone==i);
 text(s->root,62,318,342,"Tone selection is a local preview.",&rio_google_sans_14,SUB);nav(s);
}
static void accents(State*s){
 headline(s,"Accent");
 seed(s,181,137,104,true);
 constexpr float pi=3.14159265359f;
 for(int i=0;i<6;i++){
  float a=(-60+i*60)*pi/180.f;int x=233+(int)(138*cosf(a)),y=208+(int)(102*sinf(a));
  auto*hit=rect(s->root,x-25,y-24,50,48,0,24,LV_OPA_TRANSP);
  auto*o=rect(hit,7,6,36,36,swatches[i],18);
  if(s->accent==i){border(hit,INK,2);shadow(o,swatches[i],12,LV_OPA_40);}
  clickable(s,hit,CHOICE+i);
 }
 text(s->root,142,253,182,accent_names[s->accent],&rio_google_sans_bold_26,accent(s));
 text(s->root,80,323,306,"Island, rings and buttons follow",&rio_google_sans_14,SUB);
 button(s,102,358,110,42,"Back",BACK);
 button(s,224,358,140,42,"Apply",ACCENT_SAVE,true);
}
static void models(State*s){
 headline(s,"Pick a brain","Configure models on the gateway");
 const char* current=s->current_model[0]?s->current_model:"Not reported";
 card(s,125,58,"Current model",s->demo?"Demo only":current,LV_SYMBOL_SETTINGS,MINT);
 card(s,191,58,"Gateway model","Managed by the gateway",LV_SYMBOL_WIFI,BLUE);
 card(s,257,58,"Offline features","Availability depends on gateway",LV_SYMBOL_CLOSE,0x8F96A2);
 nav(s,"Next");
}
static void voice_test(State*s){
 headline(s,"Talk to RIO","Hold BOOT or mic to speak");
 seed(s,175,130,116,true);
 // Static idle microphone prompt, no synthetic recognition or waveform.
 auto*o=rect(s->root,208,255,50,50,accent(s),25);
 microphone(o,50,0x102338);
 text(s->root,71,318,324,"Voice testing requires a microphone and an authorized gateway.",&rio_google_sans_14,SUB);
 nav(s,"Next");
}
static void gestures(State*s){
 headline(s,"Three moves","Designed for the wrist");
 card(s,126,57,"Hold BOOT","Push to talk",LV_SYMBOL_AUDIO,LILAC);
 card(s,188,57,"Swipe screen","Scroll through items",LV_SYMBOL_REFRESH,BLUE);
 card(s,250,57,"Tap the island","Show details",LV_SYMBOL_LIST,MINT);
 nav(s,"Got it");
}
static void done(State*s){
 seed(s,169,88,128,true);
 text(s->root,65,235,336,"All set",&rio_google_sans_bold_26);
 char b[112];snprintf(b,sizeof b,"%s · %s · %s",persona_names[s->persona],tones[s->tone],accent_names[s->accent]);
 text(s->root,62,274,342,b,&rio_google_sans_16,accent(s));
 text(s->root,70,306,326,"Preferences save locally · sync when connected",&rio_google_sans_14,SUB);
 button(s,144,358,178,48,"Open RIO",CLOSE,true);
}
static void custom(State*s){
 headline(s,"Personalize","Make RIO yours");
 card(s,122,56,"Persona",persona_names[s->persona],LV_SYMBOL_SETTINGS,LILAC,OPEN_PERSONA);
 card(s,183,56,"Voice","Gateway-managed",LV_SYMBOL_AUDIO,BLUE,OPEN_VOICE);
 card(s,244,56,"Talk to RIO","Wake and crown",LV_SYMBOL_BLUETOOTH,MINT,OPEN_WAKE);
 card(s,305,56,"Accent",accent_names[s->accent],LV_SYMBOL_EDIT,GOLD,OPEN_ACCENT);
 button(s,178,376,110,42,"Back",BACK);
}
static void voice(State*s){
 headline(s,"Voice","Real voices on the gateway");
 card(s,128,57,"Stella","Speech output",LV_SYMBOL_AUDIO,BLUE,CHOICE,s->voice_choice==0);
 card(s,193,57,"Tide","Speech output",LV_SYMBOL_AUDIO,LILAC,CHOICE+1,s->voice_choice==1);
 button(s,102,350,112,43,"Back",BACK);button(s,222,350,142,43,"Save",NEXT,true);
}
static void wake(State*s){
 headline(s,"Talk to RIO","Actual capability depends on device");
 card(s,118,52,"Hold BOOT","Push to talk",LV_SYMBOL_AUDIO,BLUE);
 card(s,176,52,"Hey RIO","Not available here",LV_SYMBOL_WIFI,LILAC);
 card(s,234,52,"Raise to talk","Not available here",LV_SYMBOL_BLUETOOTH,MINT);
 card(s,292,52,"Speak replies","Managed by gateway",LV_SYMBOL_VOLUME_MAX,GOLD);
 button(s,179,359,108,42,"Back",BACK);
}
// The user's actual SVG scene drives the fixed visual artwork and text. Any
// choice-bearing region is replaced by real native controls and current state.
static bool source_render(State*s){
 rio_svg_native::ReadAsset reader=nullptr;void*ctx=nullptr;if(!rio_svg_bridge::source(reader,ctx)||rio_theme::light())return false;
 bool chrome_only=false;const char*id=nullptr;switch(s->page){case HELLO:id="4-onboarding/01-hello";break;case LANGUAGE:id="4-onboarding/02-language";break;case NAME:id="4-onboarding/03-name";break;
 case PHONE:id="4-onboarding/04-pair-phone";chrome_only=true;break;case GATEWAY:id="4-onboarding/05-gateway";chrome_only=true;break;case COMPUTER:id="4-onboarding/06-computer";chrome_only=true;break;
 case PERSONA:id=s->custom?"4-onboarding/14-persona":"4-onboarding/07-persona";chrome_only=s->custom;break;case TONE:id="4-onboarding/08-tone";break;case ACCENT:id=s->custom?"4-onboarding/17-accent":"4-onboarding/09-accent";chrome_only=true;break;
 case MODEL:id="4-onboarding/10-model";chrome_only=true;break;case VOICE_TEST:id="4-onboarding/11-voice-test";chrome_only=true;break;
 case GESTURES:id="4-onboarding/12-gestures";break;case DONE:id="4-onboarding/13-done";break;case VOICE:id="4-onboarding/15-voice";chrome_only=true;break;case WAKE:id="4-onboarding/16-voice-wake";chrome_only=true;break;default:return false;}
 unsigned idx=rio_svg_native::find_screen(id);auto*scene=rio_svg_native::create(s->root,idx,{reader,ctx,nullptr,nullptr,false});if(!scene)return false;if(rio_svg_native::failed_assets(scene)){rio_svg_native::destroy(scene);return false;}
 const auto& screen=rio_svg_native::screens[idx];
 auto hide_from=[&](int y){for(unsigned i=0;i<screen.count;i++){const auto&n=screen.nodes[i];if(n.y>=y)lv_obj_add_flag(rio_svg_native::node(scene,i),LV_OBJ_FLAG_HIDDEN);}};
 for(unsigned i=0;i<screen.count;i++){const auto&n=screen.nodes[i];if(n.kind==rio_svg_native::LABEL&&n.slot&&!strcmp(n.slot,"time"))lv_obj_add_flag(rio_svg_native::node(scene,i),LV_OBJ_FLAG_HIDDEN);}
 s->clock=text(s->root,90,20,286,s->page==HELLO?"R I O S":s->time,&rio_google_sans_20,s->page==HELLO?SUB:INK);
 if(chrome_only){
  // Source outer art only; QR, link status, account credentials and voice samples
  // in concept art must not be displayed as if they were real.
  for(unsigned i=0;i<screen.count;i++){const auto&n=screen.nodes[i];bool edge=n.kind==rio_svg_native::ART&&n.x<=13&&n.y<50&&n.w>=430&&n.h>=390;if(!edge)lv_obj_add_flag(rio_svg_native::node(scene,i),LV_OBJ_FLAG_HIDDEN);}
  switch(s->page){case PHONE:pair(s);break;case GATEWAY:gateway(s);break;case COMPUTER:computer(s);break;case PERSONA:personas(s);break;case ACCENT:accents(s);break;case MODEL:models(s);break;case VOICE_TEST:voice_test(s);break;case VOICE:voice(s);break;case WAKE:wake(s);break;default:break;}return true;
 }
 auto target=[&](int x,int y,int w,int h,int action){auto*o=rect(s->root,x,y,w,h,0,0,LV_OPA_TRANSP);clickable(s,o,action);};
 if(s->page==HELLO){
  // Source Start is at bottom of welcome. Keep the rendered seed and title.
  target(128,343,210,58,NEXT);button(s,134,405,130,34,"Personalize",CUSTOMIZE);button(s,269,405,64,34,"Skip",CLOSE);return true;
 }
 if(s->page==LANGUAGE){
  hide_from(157);const char* ls[]={"中文","English","日本語"};const char*local[]={"CN","US","JP"};
  for(int i=0;i<3;i++){auto*o=rect(s->root,97,159+60*i,272,53,CARD,27);if(s->lang==i)border(o,accent(s),2);text(o,16,15,180,ls[i],cjk(),INK,LV_TEXT_ALIGN_LEFT);text(o,205,19,44,local[i],&rio_google_sans_14,s->lang==i?accent(s):SUB,LV_TEXT_ALIGN_RIGHT);clickable(s,o,CHOICE+i);}
  text(s->root,59,344,348,"RIO will use your saved reply language",&rio_google_sans_14,SUB);nav(s);return true;
 }
 if(s->page==NAME){hide_from(166);const char*names[]={"Qi","Qi Gai","Friend"};for(int i=0;i<3;i++)button(s,83+i*103,191,96,43,names[i],CHOICE+i,s->name==i);char b[76];snprintf(b,sizeof b,"Nice to meet you, %s.",names[s->name]);text(s->root,65,270,336,b,&rio_google_sans_20,accent(s));nav(s);return true;}
 if(s->page==PERSONA){hide_from(126);for(int i=0;i<3;i++){auto*o=rect(s->root,65+112*i,150+(i==s->persona?0:12),104,i==s->persona?150:126,CARD,18);if(i==s->persona)border(o,accent(s),2);seed(s,84+112*i,166,64);text(o,4,92,96,persona_names[i],&rio_google_sans_bold_16,INK);clickable(s,o,CHOICE+i);}nav(s,"Next");return true;}
 if(s->page==TONE){hide_from(111);for(int i=0;i<3;i++)card(s,127+61*i,53,tones[i],tone_desc[i],nullptr,accent(s),CHOICE+i,s->tone==i);nav(s);return true;}
 if(s->page==GESTURES){target(139,335,188,64,NEXT);return true;}
 if(s->page==DONE){hide_from(230);char name[80];const char* n[]={"Qi","Qi Gai","Friend"};snprintf(name,sizeof name,"All set, %s",n[s->name]);text(s->root,59,245,348,name,&rio_google_sans_bold_26);text(s->root,58,291,350,"Preferences save locally · sync to gateway",&rio_google_sans_14,SUB);button(s,144,353,178,48,"Open RIO",CLOSE,true);return true;}
 return false;
}
static void render(State*s){
 lv_obj_clean(s->root);
 if(source_render(s))return;
 progress(s);
 s->clock=text(s->root,90,20,286,s->page==HELLO?"R I O S":s->time,&rio_google_sans_20,s->page==HELLO?SUB:INK);
 switch(s->page){
 case HELLO:{
  for(int size: {274,222,164}){
   auto*r=rect(s->root,233-size/2,195-size/2,size,size,0,LV_RADIUS_CIRCLE,LV_OPA_TRANSP);
   border(r, size==164?0x32445A:0x1C2530,1);
  }
  seed(s,159,116,148,true);
  text(s->root,60,279,346,"I'm RIO",&rio_google_sans_bold_26);
  text(s->root,60,315,346,"Your little helper on the wrist",&rio_google_sans_16,SUB);
  button(s,130,352,206,46,"Start",NEXT,true);
  button(s,134,405,130,36,"Personalize",CUSTOMIZE); button(s,270,405,62,36,"Skip",CLOSE);
  break;}
 case LANGUAGE:language(s);break;case NAME:name(s);break;
 case PHONE:pair(s);break;case GATEWAY:gateway(s);break;case COMPUTER:computer(s);break;
 case PERSONA:personas(s);break;case TONE:tone(s);break;case ACCENT:accents(s);break;
 case MODEL:models(s);break;case VOICE_TEST:voice_test(s);break;case GESTURES:gestures(s);break;
 case DONE:done(s);break;case CUSTOM:custom(s);break;case VOICE:voice(s);break;case WAKE:wake(s);break;
 }
}
static void dispatch(State*s,int action,uint32_t value=0){
 if(s->cb.dispatch)s->cb.dispatch((RioAction)action,value,s->cb.ctx);
}
static void save_profile(State*s){uint32_t packet=unsigned(s->lang)|(unsigned(s->name)<<2)|(unsigned(s->persona)<<4)|(unsigned(s->tone)<<6)|(unsigned(s->voice_choice)<<8);dispatch(s,RIO_ACT_ONBOARDING_PREF,packet);}
static void control(State*s,int action){
 if(action==CLOSE){if(s->page==DONE)save_profile(s);dispatch(s,RIO_ONBOARDING_CLOSE);return;}
 if(action>=CHOICE){
  int i=action-CHOICE;
  switch(s->page){
   case LANGUAGE:if(i<3)s->lang=i;break;
   case NAME:if(i<3)s->name=i;break;
   case PERSONA:if(i<3)s->persona=i;break;
   case TONE:if(i<3)s->tone=i;break;
   case ACCENT:if(i<6)s->accent=i;break;
   case VOICE:if(i<2)s->voice_choice=i;break;
   default:return;
  }
 }else switch(action){
 case NEXT:if(s->custom&&(s->page==PERSONA||s->page==VOICE)){save_profile(s);s->page=CUSTOM;}else if(s->page<DONE)++s->page;else {save_profile(s);dispatch(s,RIO_ONBOARDING_CLOSE);return;}break;
 case BACK:
  if(s->page==ACCENT)s->accent=s->applied_accent;
  if(s->page==HELLO){dispatch(s,RIO_ONBOARDING_CLOSE);return;}
  if(s->custom&&s->page==CUSTOM){s->custom=false;s->page=HELLO;}
  else if(s->custom)s->page=CUSTOM;else --s->page;break;
 case CUSTOMIZE:s->custom=true;s->page=CUSTOM;break;
 case OPEN_PERSONA:s->page=PERSONA;break;case OPEN_VOICE:s->page=VOICE;break;
 case OPEN_WAKE:s->page=WAKE;break;case OPEN_ACCENT:s->page=ACCENT;break;
 case ACCENT_SAVE:{int idx=s->accent;s->applied_accent=idx;s->page=s->custom?CUSTOM:MODEL;render(s);dispatch(s,RIO_ONBOARDING_ACCENT,(uint32_t)idx);return;}
 }
 render(s);
}
static void model_read(State*s,const RioModel*m){
 s->online=m->online;s->phone=m->watch_services.phone.connected;s->demo=m->demo;
 s->persisted=m->prefs_storage_available;s->storage_error=m->prefs_storage_error;
 snprintf(s->time,sizeof s->time,"%s",m->time[0]?m->time:"--:--");
 snprintf(s->current_model,sizeof s->current_model,"%s",m->chat_model);
}
static void destroy(lv_event_t*e){
 auto*o=(lv_obj_t*)lv_event_get_current_target(e);delete (State*)lv_obj_get_user_data(o);
}
}
extern "C" lv_obj_t* rio_onboarding_visual_create(lv_obj_t*parent,const RioModel*m,RioCallbacks cb){
 auto*s=new(std::nothrow) State;if(!s)return nullptr;
 auto*root=rect(parent,0,0,W,W,0);s->root=root;s->cb=cb;s->accent=s->applied_accent=rio_theme::accent()<6?rio_theme::accent():0;
 lv_obj_set_user_data(root,s);lv_obj_add_event_cb(root,destroy,LV_EVENT_DELETE,nullptr);model_read(s,m);if(m->profile_configured){s->lang=m->ui_language;s->name=m->ui_name;s->persona=m->ui_persona;s->tone=m->ui_tone;s->voice_choice=m->ui_voice;}render(s);return root;
}
extern "C" void rio_onboarding_visual_refresh(lv_obj_t*view,const RioModel*m){
 if(!view||!m)return;auto*s=(State*)lv_obj_get_user_data(view);
 if(!s)return;bool changed=s->online!=m->online||s->phone!=m->watch_services.phone.connected||s->demo!=m->demo||strcmp(s->current_model,m->chat_model);
 model_read(s,m);if(changed&&(s->page==PHONE||s->page==GATEWAY||s->page==MODEL))render(s);
 else if(s->page!=HELLO)lv_label_set_text(s->clock,s->time);
}
extern "C" bool rio_onboarding_visual_turn(lv_obj_t*view,int delta){
 if(!view||!delta)return false;auto*s=(State*)lv_obj_get_user_data(view);if(!s)return false;
 int*selection=nullptr,n=3;switch(s->page){case LANGUAGE:selection=&s->lang;break;case NAME:selection=&s->name;break;case PERSONA:selection=&s->persona;break;case TONE:selection=&s->tone;break;case ACCENT:selection=&s->accent;n=6;break;case VOICE:selection=&s->voice_choice;n=2;break;default:return false;}
 *selection=(*selection+(delta>0?1:n-1))%n;render(s);return true;
}
extern "C" bool rio_onboarding_visual_back(lv_obj_t*view){
 if(!view)return false;auto*s=(State*)lv_obj_get_user_data(view);if(!s)return false;control(s,BACK);return true;
}
extern "C" bool rio_onboarding_visual_click(lv_obj_t*view){
 if(!view)return false;auto*s=(State*)lv_obj_get_user_data(view);if(!s)return false;
 if(s->page==CUSTOM||s->page==VOICE||s->page==WAKE)return false;
 if(s->page==ACCENT)control(s,ACCENT_SAVE);
 else if(s->page==DONE)control(s,CLOSE);
 else control(s,NEXT);
 return true;
}
