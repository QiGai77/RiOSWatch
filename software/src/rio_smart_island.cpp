#include "rio_ui_i18n.h"
#include "rio_smart_island.h"
#include "rio_glass.h"
#include "rio_app.h"
#include "rio_local_music.h"
#include "rio_theme.h"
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
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_42)
namespace {
enum Kind:uint8_t{CALL,ALARM,APPROVAL,TIMER,TRANSFER,NAV,CALENDAR,NOTICE,MUSIC,TASK,WORKOUT,CHARGING};
constexpr uint32_t ink=0xE8E7ED,muted=0xA1A3AC,mint=0xA4DCC5,red=0xF28B82,amber=0xFFD366,blue=0xA8C7FA,pink=0xF1B3D3,lilac=0xCDB5FF;
struct Item{Kind kind=TASK;uint32_t id=0,seq=0,scope=0;int priority=0;uint32_t color=blue;char title[80]{},sub[160]{},value[24]{};bool answer=false,hangup=false;bool playing=false,speaker_busy=false;int progress=-1;char elapsed[24]{},duration[24]{},distance[24]{},pace[24]{},heart[24]{};};
lv_color_t co(uint32_t c){return rio_theme::color(c);}
void pos(lv_obj_t*o,int x,int y,int w,int h){lv_obj_align(o,LV_ALIGN_TOP_LEFT,x,y);lv_obj_set_size(o,w,h);}
void visible(lv_obj_t*o,bool v){if(v)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
lv_obj_t*box(lv_obj_t*p,int x,int y,int w,int h,int r,uint32_t c,lv_opa_t a=LV_OPA_COVER){auto*o=lv_obj_create(p);lv_obj_remove_style_all(o);pos(o,x,y,w,h);lv_obj_set_style_radius(o,r,0);lv_obj_set_style_bg_color(o,co(c),0);lv_obj_set_style_bg_opa(o,a,0);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));return o;}
const lv_font_t* font(const lv_font_t*f){static lv_font_t f14=rio_google_sans_14,f16=rio_google_sans_16,b16=rio_google_sans_bold_16,f20=rio_google_sans_20;f14.fallback=f16.fallback=b16.fallback=f20.fallback=&rio_font_cjk;return f==&rio_google_sans_14?&f14:f==&rio_google_sans_16?&f16:f==&rio_google_sans_bold_16?&b16:f==&rio_google_sans_20?&f20:f;}
lv_obj_t*label(lv_obj_t*p,int x,int y,int w,int h,const lv_font_t*f,uint32_t c,const char*s,lv_text_align_t align=LV_TEXT_ALIGN_LEFT){auto*o=lv_label_create(p);lv_obj_remove_style_all(o);pos(o,x,y,w,h);lv_obj_set_style_text_font(o,font(f),0);lv_obj_set_style_text_color(o,co(c),0);lv_obj_set_style_text_align(o,align,0);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);lv_label_set_text(o,rio_ui_i18n::caption(s));lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;}
void text(lv_obj_t*o,const char*s){if(strcmp(lv_label_get_text(o),s))lv_label_set_text(o,s);}
void fg(lv_obj_t*o,uint32_t c){lv_obj_set_style_text_color(o,co(c),0);}
void bg(lv_obj_t*o,uint32_t c){lv_obj_set_style_bg_color(o,co(c),0);}
void border(lv_obj_t*o,uint32_t c){lv_obj_set_style_border_width(o,1,0);lv_obj_set_style_border_color(o,co(c),0);lv_obj_set_style_border_opa(o,LV_OPA_COVER,0);}
const char* symbol(Kind k){switch(k){case CALL:return LV_SYMBOL_CALL;case ALARM:case TIMER:return LV_SYMBOL_BELL;case TRANSFER:return LV_SYMBOL_DOWNLOAD;case NAV:return LV_SYMBOL_LEFT;case CALENDAR:return LV_SYMBOL_LIST;case NOTICE:return LV_SYMBOL_BELL;case MUSIC:return LV_SYMBOL_AUDIO;case WORKOUT:return LV_SYMBOL_PLAY;case CHARGING:return LV_SYMBOL_CHARGE;case APPROVAL:return LV_SYMBOL_RIGHT;default:return LV_SYMBOL_LIST;}}
uint32_t hash(const char*s){uint32_t h=2166136261u;for(;*s;s++)h=(h^uint8_t(*s))*16777619u;return h?h:1;}
bool local_charging(const RioModel&m){return (m.local_sensors.valid&RIO_SENSOR_CHARGING)?m.local_sensors.charging:m.watch_services.charging.status==RIO_DATA_AVAILABLE&&m.watch_services.charging.value>0.5f;}
int battery(const RioModel&m){if(m.local_sensors.valid&RIO_SENSOR_BATTERY)return int(std::lround(m.local_sensors.battery_pct));if(m.watch_services.battery_pct.status==RIO_DATA_AVAILABLE)return int(std::lround(m.watch_services.battery_pct.value));return m.battery<=100?m.battery:-1;}
void send(RioCallbacks c,RioAction a,uint32_t n=0){if(c.dispatch)c.dispatch(a,n,c.ctx);}
struct Row{lv_obj_t*bg{},*icon{},*glyph{},*title{},*sub{},*value{};};
enum class Act:uint8_t{None,Compact,List,Row,Primary,Secondary,Middle,Detail,Fold,Settings};
struct Binding{struct RioSmartIsland*i{};Act op{};unsigned row{};lv_obj_t*o{};};
struct Touch{Act op=Act::None;uint32_t scope=0,id=0,seq=0;Kind kind=TASK;unsigned row=0;bool answer=false,hang=false,playing=false,speaker_busy=false;lv_point_t start{};};
}
struct RioSmartIsland{
 lv_obj_t*root{},*pill{},*pillIcon{},*pillGlyph{},*pillTitle{},*pillSub{},*pillValue{},*batteryBar{},*batteryFill{},*more{},*moreText{},*scrim{},*card{},*heading{},*detailIcon{},*detailGlyph{},*detailTitle{},*detailSub{},*detailValue{},*primary{},*primaryText{},*secondary{},*secondaryText{},*hint{},*gear{},*middle{},*middleText{},*detail{},*detailText{},*trackBar{},*trackFill{},*metric[3]{},*metricName[3]{},*metricValue[3]{};
 Row rows[4]{};Binding bind[16]{};unsigned nb=0;RioCallbacks cb{};void(*changed)(void*)=nullptr;void*ctx=nullptr;Item item[12]{};unsigned count=0,focus=0,offset=0;bool shown=false,list=false,expanded=false;uint32_t epoch=0;Touch press{};uint8_t mask=RIO_ISLAND_DEFAULT;uint32_t alarm_seen=0;bool timerSeen=false;
};
namespace {
Item* selected(RioSmartIsland&i){return i.count?&i.item[i.focus<i.count?i.focus:0]:nullptr;}
void add(RioSmartIsland&i,Kind k,int priority,uint32_t color,uint32_t id,uint32_t seq,const char*title,const char*sub,const char*val,bool answer=false,bool hang=false){if(i.count>=12)return;auto&t=i.item[i.count++];t={};t.kind=k;t.priority=priority;t.id=id;t.seq=seq;t.scope=i.epoch;t.color=color;t.answer=answer;t.hangup=hang;snprintf(t.title,sizeof t.title,"%s",title);snprintf(t.sub,sizeof t.sub,"%s",sub);snprintf(t.value,sizeof t.value,"%s",val);}
const char* primary_name(const Item&t){switch(t.kind){case CALL:return t.answer?"Answer":t.hangup?"Hang up":"Open phone";case ALARM:return "Stop";case NOTICE:return "Open";case APPROVAL:return "Review";case TASK:return "Open tasks";case TRANSFER:return "Files";case NAV:return "View direction";default:return "Open";}}
const char* secondary_name(const Item&t){switch(t.kind){case ALARM:return t.id==RIO_APP_ALARM?"Snooze":"Close";case NOTICE:return "Draft with RIO";default:return "Close";}}
void button(lv_obj_t*o,lv_obj_t*l,int x,int y,int w,int h,const char*name,uint32_t c,uint32_t tc){pos(o,x,y,w,h);lv_obj_set_style_radius(o,h/2,0);pos(l,0,(h-20)/2,w,24);text(l,name);bg(o,c);fg(l,tc);}
void layout(RioSmartIsland&i){
 Item*t=selected(i);i.shown=t!=nullptr;visible(i.root,i.shown);if(!t)return;
 lv_obj_remove_state(i.primary,LV_STATE_DISABLED);
 visible(i.pill,!i.expanded);visible(i.more,!i.expanded&&i.count>1);visible(i.scrim,i.expanded);visible(i.card,i.expanded);visible(i.hint,i.expanded);visible(i.gear,i.expanded&&i.list);
 int w=i.count>1?218:248,x=i.count>1?110:109;pos(i.pill,x,50,w,48);pos(i.pillTitle,48,t->sub[0]?6:15,w-110,20);pos(i.pillSub,48,25,w-104,16);pos(i.pillValue,w-64,15,55,22);
 bg(i.pillIcon,t->color);text(i.pillGlyph,symbol(t->kind));text(i.pillTitle,t->title);text(i.pillSub,t->sub);text(i.pillValue,t->value);fg(i.pillValue,t->color);char b[32];if(i.count>1){unsigned next=(i.focus+1)%i.count;auto&other=i.item[next];if(i.count==2){lv_obj_set_style_text_font(i.moreText,&lv_font_montserrat_20,0);text(i.moreText,symbol(other.kind));fg(i.moreText,other.color);}else{lv_obj_set_style_text_font(i.moreText,&rio_google_sans_bold_16,0);snprintf(b,sizeof b,"+%u",i.count-1);text(i.moreText,b);fg(i.moreText,ink);}}
 bool charging=t->kind==CHARGING;visible(i.batteryBar,charging);visible(i.pillIcon,!charging);if(charging){pos(i.pillTitle,16,15,108,20);int pct=atoi(t->value);lv_obj_set_width(i.batteryFill,t->value[0]?std::max(0,std::min(39,39*pct/100)):0);pos(i.pillValue,w-64,15,55,22);}rio_glass::panel(i.pill,0x24262B,t->kind==TRANSFER?t->color:0x474A54,true);
 if(!i.expanded)return;
 pos(i.card,63,50,340,i.list?326:t->kind==WORKOUT?282:260);rio_glass::panel(i.card,i.list?0x25272D:t->kind==ALARM||t->kind==TIMER?0x302721:t->kind==NOTICE?0x2C2733:t->kind==MUSIC?0x30212C:t->kind==WORKOUT?0x20332B:0x262C30,i.list?0x535862:t->kind==ALARM||t->kind==TIMER?0x776052:t->kind==NOTICE||t->kind==MUSIC?0x62566E:0x53646A);
 visible(i.heading,i.list);for(auto&r:i.rows)visible(r.bg,false);
 visible(i.middle,false);visible(i.detail,false);visible(i.trackBar,false);for(auto*o:i.metric)visible(o,false);
 button(i.primary,i.primaryText,174,198,142,46,"Open",mint,0x142027);
 button(i.secondary,i.secondaryText,24,198,142,46,"Close",0x25262B,ink);

 for(auto*o:{i.detailIcon,i.detailTitle,i.detailSub,i.detailValue,i.primary,i.secondary})visible(o,!i.list);
 if(i.list){snprintf(b,sizeof b,"PRIORITY ORDER · %u",i.count);text(i.heading,b);i.offset=(i.focus/4)*4;
  for(unsigned n=0;n<4&&i.offset+n<i.count;n++){auto&r=i.rows[n];auto&a=i.item[i.offset+n];visible(r.bg,true);bg(r.bg,i.offset+n==i.focus?0x25282F:0x1C1D22);bg(r.icon,a.color);text(r.glyph,symbol(a.kind));text(r.title,a.title);text(r.sub,a.sub);text(r.value,a.value);fg(r.value,a.color);}
  pos(i.hint,96,390,274,22);text(i.hint,"Swipe to pick · tap to open");
 }else{
  for(auto*l:{i.primaryText,i.secondaryText,i.middleText,i.detailText})lv_obj_set_style_text_font(l,&rio_google_sans_bold_16,0);
  lv_obj_set_style_radius(i.detailIcon,24,0);lv_obj_set_style_bg_grad_dir(i.detailIcon,LV_GRAD_DIR_NONE,0);pos(i.detailGlyph,0,13,48,26);
  bg(i.detailIcon,t->color);text(i.detailGlyph,symbol(t->kind));
  pos(i.detailIcon,146,23,48,48);pos(i.detailTitle,26,83,288,30);pos(i.detailSub,24,114,292,44);pos(i.detailValue,40,160,260,44);
  lv_obj_set_style_text_align(i.detailTitle,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_align(i.detailSub,LV_TEXT_ALIGN_CENTER,0);
  lv_obj_set_style_text_font(i.detailValue,&rio_google_sans_bold_26,0);
  text(i.detailTitle,t->title);text(i.detailSub,t->sub);text(i.detailValue,t->value);fg(i.detailValue,t->color);
  if(t->kind==ALARM){pos(i.detailValue,24,84,292,60);lv_obj_set_style_text_font(i.detailValue,&rio_google_sans_42,0);fg(i.detailValue,ink);pos(i.detailSub,24,146,292,30);text(i.detailSub,t->id==RIO_APP_ALARM?"Wake up · Daily alarm":"Time is up");visible(i.detailTitle,false);}
  if(t->kind==NOTICE){pos(i.detailIcon,24,26,44,44);pos(i.detailTitle,80,28,234,28);lv_obj_set_style_text_align(i.detailTitle,LV_TEXT_ALIGN_LEFT,0);pos(i.detailSub,24,86,292,86);lv_obj_set_style_text_align(i.detailSub,LV_TEXT_ALIGN_LEFT,0);text(i.detailValue,"");}
  if(t->kind==CALL){text(i.detailValue,"");pos(i.detailIcon,135,24,70,70);lv_obj_set_style_radius(i.detailIcon,35,0);pos(i.detailGlyph,0,22,70,30);bg(i.detailIcon,0x7199EE);pos(i.detailTitle,24,107,292,30);pos(i.detailSub,24,140,292,30);}


  text(i.primaryText,primary_name(*t));bg(i.primary,t->kind==ALARM?red:t->color);fg(i.primaryText,0x142027);text(i.secondaryText,secondary_name(*t));pos(i.hint,95,332,276,22);text(i.hint,"Swipe up to fold");
  if(t->kind==MUSIC){
   pos(i.detailIcon,24,26,70,70);lv_obj_set_style_radius(i.detailIcon,15,0);pos(i.detailGlyph,0,23,70,30);bg(i.detailIcon,0xF29491);lv_obj_set_style_bg_grad_color(i.detailIcon,co(0x8052CC),0);lv_obj_set_style_bg_grad_dir(i.detailIcon,LV_GRAD_DIR_VER,0);
   pos(i.detailTitle,108,34,206,26);pos(i.detailSub,108,62,206,30);lv_obj_set_style_text_align(i.detailTitle,LV_TEXT_ALIGN_LEFT,0);lv_obj_set_style_text_align(i.detailSub,LV_TEXT_ALIGN_LEFT,0);visible(i.detailValue,false);
   visible(i.trackBar,t->progress>=0);pos(i.trackBar,24,120,292,5);bg(i.trackFill,pink);lv_obj_set_width(i.trackFill,292*std::max(0,t->progress)/100);
   for(int n=0;n<2;n++){visible(i.metric[n],true);pos(i.metric[n],n?166:24,132,150,24);text(i.metricValue[n],n?t->duration:t->elapsed);pos(i.metricValue[n],0,0,150,24);lv_obj_set_style_text_font(i.metricValue[n],&rio_google_sans_14,0);lv_obj_set_style_text_align(i.metricValue[n],n?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT,0);visible(i.metricName[n],false);}
   visible(i.middle,true);visible(i.detail,true);
   button(i.secondary,i.secondaryText,64,170,56,56,LV_SYMBOL_PREV,0x25262B,ink);
   button(i.primary,i.primaryText,137,166,66,66,t->speaker_busy?"Busy":t->playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY,t->speaker_busy?0x25262B:ink,t->speaker_busy?muted:0x22242A);
   button(i.middle,i.middleText,220,170,56,56,LV_SYMBOL_NEXT,0x25262B,ink);
   button(i.detail,i.detailText,284,184,36,30,LV_SYMBOL_RIGHT,0x25262B,ink);
   for(auto*l:{i.primaryText,i.secondaryText,i.middleText,i.detailText})lv_obj_set_style_text_font(l,&lv_font_montserrat_20,0);
   if(t->speaker_busy){lv_obj_add_state(i.primary,LV_STATE_DISABLED);lv_obj_set_style_text_font(i.primaryText,&rio_google_sans_14,0);}
  }else if(t->kind==TIMER){
   visible(i.detailIcon,false);pos(i.detailTitle,24,28,292,24);pos(i.detailValue,24,61,292,63);lv_obj_set_style_text_font(i.detailValue,&rio_google_sans_42,0);fg(i.detailValue,ink);pos(i.detailSub,24,126,292,24);
   visible(i.trackBar,t->progress>=0);pos(i.trackBar,24,158,292,6);bg(i.trackFill,amber);lv_obj_set_width(i.trackFill,292*std::max(0,t->progress)/100);
   visible(i.middle,true);button(i.secondary,i.secondaryText,24,182,92,50,"+1 min",0x25262B,ink);button(i.primary,i.primaryText,124,182,92,50,t->playing?"Pause":"Resume",amber,0x312409);button(i.middle,i.middleText,224,182,92,50,"Stop",0x402322,red);
  }else if(t->kind==WORKOUT){
   pos(i.detailIcon,24,25,44,44);pos(i.detailGlyph,0,10,44,26);pos(i.detailTitle,80,26,234,26);pos(i.detailSub,80,51,234,22);lv_obj_set_style_text_align(i.detailTitle,LV_TEXT_ALIGN_LEFT,0);lv_obj_set_style_text_align(i.detailSub,LV_TEXT_ALIGN_LEFT,0);visible(i.detailValue,false);
   const char*names[]={"km","pace /km","heart bpm"};const char*values[]={t->distance,t->pace,t->heart};
   for(int n=0;n<3;n++){visible(i.metric[n],true);pos(i.metric[n],24+n*100,96,92,55);pos(i.metricValue[n],0,0,92,30);lv_obj_set_style_text_font(i.metricValue[n],&rio_google_sans_20,0);lv_obj_set_style_text_align(i.metricValue[n],LV_TEXT_ALIGN_CENTER,0);text(i.metricValue[n],values[n][0]?values[n]:"—");visible(i.metricName[n],true);text(i.metricName[n],names[n]);}
   visible(i.detail,true);button(i.detail,i.detailText,24,157,292,32,"Workout details",0x24262B,muted);button(i.primary,i.primaryText,24,205,142,50,t->playing?"Pause":"Resume",0x25262B,ink);button(i.secondary,i.secondaryText,174,205,142,50,"End",0x402322,red);pos(i.hint,95,350,276,22);
  }

 }
}
void changed(RioSmartIsland&i){layout(i);if(i.changed)i.changed(i.ctx);}
void open(RioSmartIsland&i,Item&t){switch(t.kind){
 case CALL:if(t.answer)send(i.cb,RIO_ACT_ISLAND_ANSWER,t.seq);else if(t.hangup)send(i.cb,RIO_ACT_ISLAND_HANGUP,t.seq);else send(i.cb,RIO_ACT_DETAIL,RIO_APP_PHONE);break;
 case ALARM:send(i.cb,RIO_ACT_APP_ACTION,(uint32_t(t.id)<<16)|5);break;
 case APPROVAL:send(i.cb,RIO_ACT_APPROVAL_VIEW,t.id);break;case TASK:send(i.cb,RIO_ACT_TASKS);send(i.cb,RIO_ACT_SELECT_TASK,t.id);break;
 case TIMER:send(i.cb,RIO_ACT_DETAIL,RIO_APP_TIMER);break;
 case MUSIC:if(t.seq==1)send(i.cb,RIO_ACT_DETAIL,RIO_APP_LOCAL_MUSIC);else send(i.cb,RIO_ACT_MUSIC);break;
 case WORKOUT:send(i.cb,RIO_ACT_DETAIL,RIO_APP_WORKOUT);break;
 case CHARGING:send(i.cb,RIO_ACT_DETAIL,RIO_APP_BATTERY);break;
 case CALENDAR:send(i.cb,RIO_ACT_DETAIL,RIO_APP_CALENDAR);break;
 case NOTICE:send(i.cb,RIO_ACT_DETAIL,RIO_APP_NOTIFICATIONS);break;
 case TRANSFER:send(i.cb,RIO_ACT_DETAIL,RIO_APP_FILES);break;
 case NAV:/* Direction is displayed live on the island; there is no map app yet. */i.expanded=true;i.list=false;changed(i);break;
 }}
Touch intent(RioSmartIsland&i,Act op,unsigned row){Touch p{};p.op=op;p.row=row;auto*t=selected(i);if(op==Act::Row){if(i.offset+row>=i.count)return {};t=&i.item[i.offset+row];}if(t){p.id=t->id;p.seq=t->seq;p.scope=t->scope;p.kind=t->kind;p.answer=t->answer;p.hang=t->hangup;p.playing=t->playing;p.speaker_busy=t->speaker_busy;}else p.op=Act::None;return p;}
bool same(const Touch&a,const Touch&b){return a.op!=Act::None&&a.op==b.op&&a.id==b.id&&a.kind==b.kind&&a.scope==b.scope&&a.seq==b.seq&&a.answer==b.answer&&a.hang==b.hang&&a.playing==b.playing&&a.speaker_busy==b.speaker_busy;}
void action(RioSmartIsland&i,Act a,unsigned row){auto*t=selected(i);if(!t)return;switch(a){
 case Act::Compact:i.expanded=true;i.list=false;break;case Act::List:i.expanded=true;i.list=true;break;case Act::Row:if(i.offset+row<i.count){i.focus=i.offset+row;i.list=false;i.expanded=true;}break;
 case Act::Primary:
  if(t->kind==MUSIC){if(t->seq==1){if(!t->speaker_busy&&!rio_local_view().speaker_busy)send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_LOCAL_MUSIC)<<16)|1);}else send(i.cb,RIO_ACT_PLAY_PAUSE);}
  else if(t->kind==TIMER||t->kind==WORKOUT)send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(t->kind==TIMER?RIO_APP_TIMER:RIO_APP_WORKOUT)<<16)|1);
  else open(i,*t);break;
 case Act::Detail:open(i,*t);break;
 case Act::Middle:if(t->kind==MUSIC){if(t->seq==1)send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_LOCAL_MUSIC)<<16)|3);else send(i.cb,RIO_ACT_TRACK_NEXT);}else if(t->kind==TIMER){send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_TIMER)<<16)|2);i.expanded=false;}break;
 case Act::Secondary:if(t->kind==MUSIC){if(t->seq==1)send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_LOCAL_MUSIC)<<16)|2);else send(i.cb,RIO_ACT_TRACK_PREV);}
 else if(t->kind==TIMER)send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_TIMER)<<16)|3);
 else if(t->kind==WORKOUT){send(i.cb,RIO_ACT_ISLAND_CONTROL,(uint32_t(RIO_APP_WORKOUT)<<16)|2);i.expanded=false;}
 else if(t->kind==ALARM&&t->id==RIO_APP_ALARM)send(i.cb,RIO_ACT_ISLAND_SNOOZE);else if(t->kind==NOTICE)send(i.cb,RIO_ACT_ISLAND_NOTIFICATION_DRAFT,t->id);else{i.expanded=false;i.list=false;}break;
 case Act::Fold:i.expanded=false;i.list=false;break;case Act::Settings:send(i.cb,RIO_ACT_ISLAND_SETTINGS);break;default:break;}changed(i);}
void event(lv_event_t*e){auto c=lv_event_get_code(e);if(c!=LV_EVENT_PRESSED&&c!=LV_EVENT_LONG_PRESSED&&c!=LV_EVENT_PRESS_LOST&&c!=LV_EVENT_RELEASED)return;auto*b=(Binding*)lv_event_get_user_data(e);if(!b||!b->i)return;auto&i=*b->i;if(c==LV_EVENT_PRESSED){i.press=intent(i,b->op,b->row);if(auto*d=lv_indev_active())lv_indev_get_point(d,&i.press.start);}
 else if(c==LV_EVENT_LONG_PRESSED&&b->op==Act::Compact){i.press={};send(i.cb,RIO_ACT_ISLAND_SETTINGS);}
 else if(c==LV_EVENT_PRESS_LOST){i.press={};}
 else if(c==LV_EVENT_RELEASED){auto p=i.press;i.press={};if(!same(p,intent(i,b->op,b->row)))return;lv_point_t end=p.start;if(auto*d=lv_indev_active())lv_indev_get_point(d,&end);if(i.expanded&&p.start.y-end.y>35){action(i,Act::Fold,0);return;}lv_area_t area;lv_obj_get_coords(b->o,&area);if(end.x<area.x1||end.x>area.x2||end.y<area.y1||end.y>area.y2||abs(end.x-p.start.x)>35||abs(end.y-p.start.y)>35)return;action(i,b->op,b->row);}}
void bind(RioSmartIsland&i,lv_obj_t*o,Act a,unsigned row=0){if(i.nb>=sizeof i.bind/sizeof i.bind[0])return;auto&b=i.bind[i.nb++];b={&i,a,row,o};lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);for(auto c:{LV_EVENT_PRESSED,LV_EVENT_LONG_PRESSED,LV_EVENT_PRESS_LOST,LV_EVENT_RELEASED})lv_obj_add_event_cb(o,event,c,&b);}
}
RioSmartIsland* rio_smart_island_create(lv_obj_t*p,RioCallbacks cb,void(*change)(void*),void*ctx){
 auto*i=new(std::nothrow)RioSmartIsland;if(!i)return nullptr;i->cb=cb;i->changed=change;i->ctx=ctx;i->root=box(p,0,0,466,466,0,0,LV_OPA_TRANSP);
 i->pill=box(i->root,109,50,248,48,24,0x131417);rio_glass::install(i->pill,true);border(i->pill,0x303136);bind(*i,i->pill,Act::Compact);
 i->pillIcon=box(i->pill,8,8,32,32,16,mint);i->pillGlyph=label(i->pillIcon,0,7,32,23,&lv_font_montserrat_16,0x15202C,LV_SYMBOL_LIST,LV_TEXT_ALIGN_CENTER);
 i->pillTitle=label(i->pill,48,7,145,20,&rio_google_sans_bold_16,ink,"");i->pillSub=label(i->pill,48,25,145,18,&rio_google_sans_14,muted,"");i->pillValue=label(i->pill,183,15,58,24,&rio_google_sans_bold_16,mint,"",LV_TEXT_ALIGN_RIGHT);i->batteryBar=box(i->pill,118,14,45,21,5,0x121316);border(i->batteryBar,0x779D8A);i->batteryFill=box(i->batteryBar,3,3,20,15,3,mint);
 i->more=box(i->root,333,50,48,48,24,0x131417);border(i->more,0x303136);i->moreText=label(i->more,0,14,48,24,&rio_google_sans_bold_16,ink,"+1",LV_TEXT_ALIGN_CENTER);bind(*i,i->more,Act::List);
 i->scrim=box(i->root,0,47,466,419,0,0,LV_OPA_40);bind(*i,i->scrim,Act::Fold);
 i->card=box(i->root,63,50,340,326,44,0x15161A);rio_glass::install(i->card);border(i->card,0x303136);bind(*i,i->card,Act::Fold);
 i->heading=label(i->card,32,22,276,20,&rio_google_sans_14,muted,"ON THE ISLAND",LV_TEXT_ALIGN_CENTER);
 for(unsigned n=0;n<4;n++){auto&r=i->rows[n];r.bg=box(i->card,20,46+62*n,300,56,28,0x202126);bind(*i,r.bg,Act::Row,n);r.icon=box(r.bg,12,12,32,32,16,mint);r.glyph=label(r.icon,0,7,32,24,&lv_font_montserrat_16,0x142027,"",LV_TEXT_ALIGN_CENTER);r.title=label(r.bg,54,10,174,20,&rio_google_sans_bold_16,ink,"");r.sub=label(r.bg,54,29,180,19,&rio_google_sans_14,muted,"");r.value=label(r.bg,236,19,52,24,&rio_google_sans_bold_16,mint,"",LV_TEXT_ALIGN_RIGHT);}
 i->detailIcon=box(i->card,146,23,48,48,24,mint);i->detailGlyph=label(i->detailIcon,0,13,48,26,&lv_font_montserrat_20,0x142027,"",LV_TEXT_ALIGN_CENTER);
 i->detailTitle=label(i->card,26,83,288,30,&rio_google_sans_20,ink,"",LV_TEXT_ALIGN_CENTER);i->detailSub=label(i->card,24,114,292,44,&rio_google_sans_16,muted,"",LV_TEXT_ALIGN_CENTER);lv_label_set_long_mode(i->detailSub,LV_LABEL_LONG_MODE_WRAP);
 i->detailValue=label(i->card,40,160,260,32,&rio_google_sans_bold_26,mint,"",LV_TEXT_ALIGN_CENTER);
 i->primary=box(i->card,174,198,142,46,23,mint);i->primaryText=label(i->primary,0,14,142,23,&rio_google_sans_bold_16,0x142027,"Open",LV_TEXT_ALIGN_CENTER);bind(*i,i->primary,Act::Primary);
 i->secondary=box(i->card,24,198,142,46,23,0x25262B);i->secondaryText=label(i->secondary,0,14,142,23,&rio_google_sans_bold_16,ink,"Close",LV_TEXT_ALIGN_CENTER);bind(*i,i->secondary,Act::Secondary);
 i->middle=box(i->card,0,0,56,56,28,0x25262B);i->middleText=label(i->middle,0,14,56,24,&rio_google_sans_bold_16,ink,"",LV_TEXT_ALIGN_CENTER);bind(*i,i->middle,Act::Middle);
 i->detail=box(i->card,0,0,56,46,23,0x25262B);i->detailText=label(i->detail,0,14,56,24,&rio_google_sans_bold_16,ink,"",LV_TEXT_ALIGN_CENTER);bind(*i,i->detail,Act::Detail);
 i->trackBar=box(i->card,24,120,292,5,3,0x303239);i->trackFill=box(i->trackBar,0,0,100,5,3,pink);
 for(int n=0;n<3;n++){i->metric[n]=box(i->card,0,0,92,55,0,0,LV_OPA_TRANSP);i->metricValue[n]=label(i->metric[n],0,0,92,30,&rio_google_sans_20,ink,"",LV_TEXT_ALIGN_CENTER);i->metricName[n]=label(i->metric[n],0,30,92,20,&rio_google_sans_14,muted,"",LV_TEXT_ALIGN_CENTER);}
 i->hint=label(i->root,95,390,276,24,&rio_google_sans_14,muted,"",LV_TEXT_ALIGN_CENTER);bind(*i,i->hint,Act::Fold);
 i->gear=box(i->card,274,15,35,30,15,0x24262C);label(i->gear,0,7,35,21,&lv_font_montserrat_14,muted,LV_SYMBOL_SETTINGS,LV_TEXT_ALIGN_CENTER);bind(*i,i->gear,Act::Settings);
 visible(i->root,false);return i;
}
RioSmartState rio_smart_island_refresh(RioSmartIsland*i,const RioModel*m,bool task_present){
 if(!i||!m)return {};auto*prev=selected(*i);bool had=prev!=nullptr;Kind prior=had?prev->kind:TASK;uint32_t id=had?prev->id:0;unsigned oldCount=i->count;
 if(i->epoch!=m->service_epoch){i->press={};i->expanded=i->list=false;had=false;}
 i->epoch=m->service_epoch;i->mask=m->island_mask;i->count=0;char a[160],b[40];
 const auto&s=m->watch_services;
 if(m->online&&s.phone.connected&&(s.phone.state==RIO_CALL_RINGING||s.phone.state==RIO_CALL_ACTIVE||s.phone.state==RIO_CALL_HELD)){bool ring=s.phone.state==RIO_CALL_RINGING;add(*i,CALL,100,ring?mint:blue,hash(s.phone.target_id),m->watch_services_seq,ring?"Incoming call":"Phone call",ring?"Via paired phone":"Call in progress","",rio_phone_can_answer(&s.phone),rio_phone_can_hangup(&s.phone));}
 if((m->island_mask&RIO_ISLAND_TIMERS)&&(m->alarm_ringing||m->timer_ringing)){unsigned time=m->alarm_ringing?m->alarm_minutes:0;snprintf(a,sizeof a,"%02u:%02u",time/60,time%60);add(*i,ALARM,95,red,m->alarm_ringing?RIO_APP_ALARM:RIO_APP_TIMER,0,m->alarm_ringing?"Alarm":"Timer finished",m->alarm_ringing?"Wake up":"Time is up",m->alarm_ringing?a:"00:00");}
 if(m->approval_valid&&task_present&&m->approval.id&&m->approval.expires_in_ms){const char*title=m->approval.action;const char*sub="Needs approval";for(unsigned n=0;n<m->task_count;n++)if(m->tasks[n].id==m->approval.task_id){sub=m->tasks[n].title;break;}snprintf(b,sizeof b,"%us",unsigned((uint64_t(m->approval.expires_in_ms)+999)/1000));add(*i,APPROVAL,90,amber,m->approval.id,0,title,sub,b);}
 i->timerSeen=m->timer_active||m->timer_running;
 if((m->island_mask&RIO_ISLAND_TIMERS)&&i->timerSeen){snprintf(b,sizeof b,"%02u:%02u",m->timer_seconds/60,m->timer_seconds%60);add(*i,TIMER,75,amber,1,0,"Timer",m->timer_running?"Counting down":"Paused",b);i->item[i->count-1].playing=m->timer_running;if(m->timer_total_seconds)i->item[i->count-1].progress=int(std::min<unsigned>(100,m->timer_seconds*100u/m->timer_total_seconds));}
 if(m->online&&m->island_transfer.valid&&m->island_transfer.ttl_ms){if(m->island_transfer.progress>=0)snprintf(b,sizeof b,"%d%%",m->island_transfer.progress);else snprintf(b,sizeof b,"Live");add(*i,TRANSFER,73,0x9DD9EF,m->island_transfer.id,0,m->island_transfer.title,m->island_transfer.subtitle,b);}
 if(m->online&&m->island_navigation.valid&&m->island_navigation.ttl_ms){snprintf(b,sizeof b,"%u m",unsigned(m->island_navigation.distance_m));add(*i,NAV,85,blue,m->island_navigation.id,0,m->island_navigation.instruction,m->island_navigation.street,b);}
 if(m->online&&m->civil_time_valid&&s.calendar_status==RIO_DATA_AVAILABLE){const RioCalendarEvent* e=nullptr;for(unsigned n=0;n<s.calendar_count;n++){const auto&v=s.calendar[n];if(v.starts_at>=m->utc_seconds&&v.starts_at-m->utc_seconds<=900&&(!e||v.starts_at<e->starts_at))e=&v;}if(e){snprintf(b,sizeof b,"%lld min",(long long)((e->starts_at-m->utc_seconds+59)/60));add(*i,CALENDAR,78,red,hash(e->title)^uint32_t(e->starts_at),0,e->title,"Upcoming event",b);}}
 if((m->island_mask&RIO_ISLAND_NOTICES)&&m->online&&!m->dnd&&s.notifications_status==RIO_DATA_AVAILABLE){for(unsigned n=0;n<s.notification_count;n++)if(!s.notifications[n].read){auto&v=s.notifications[n];add(*i,NOTICE,65,lilac,v.id,m->watch_services_seq,v.title,v.body,"New");break;}}
 auto localMusic=rio_local_view();if((m->island_mask&RIO_ISLAND_MUSIC)&&(localMusic.state==RioPlayState::Playing||localMusic.state==RioPlayState::Paused)&&localMusic.track){snprintf(b,sizeof b,"%u:%02u",unsigned(localMusic.position_ms/60000),unsigned(localMusic.position_ms/1000%60));add(*i,MUSIC,54,pink,uint32_t(localMusic.index+1),1,localMusic.track->title?localMusic.track->title:"Local music",localMusic.speaker_busy?"Speaker busy":localMusic.track->artist?localMusic.track->artist:"",b);
 auto& q=i->item[i->count-1];q.playing=localMusic.state==RioPlayState::Playing;q.speaker_busy=localMusic.speaker_busy;snprintf(q.elapsed,sizeof q.elapsed,"%s",b);if(localMusic.duration_ms){snprintf(q.duration,sizeof q.duration,"%u:%02u",unsigned(localMusic.duration_ms/60000),unsigned(localMusic.duration_ms/1000%60));q.progress=int(std::min<uint64_t>(100,uint64_t(localMusic.position_ms)*100/localMusic.duration_ms));}}else if((m->island_mask&RIO_ISLAND_MUSIC)&&(m->playing||(m->online&&s.music_status==RIO_DATA_AVAILABLE&&(s.music_playing||(had&&prior==MUSIC&&s.music_selected_valid))))){const char*title=s.music_selected_valid?s.music_selected.title:m->track;const char*artist=s.music_selected_valid?s.music_selected.artist:m->artist;if(title[0]){if(s.music_position_ms>=0)snprintf(b,sizeof b,"%lld:%02lld",(long long)(s.music_position_ms/60000),(long long)(s.music_position_ms/1000%60));else b[0]=0;add(*i,MUSIC,54,pink,s.music_selected_valid&&s.music_selected.id?s.music_selected.id:hash(title),0,title,artist,b);auto&q=i->item[i->count-1];q.playing=m->playing||s.music_playing;snprintf(q.elapsed,sizeof q.elapsed,"%s",b);
 if(s.music_selected_valid&&s.music_selected.duration_ms>0&&s.music_position_ms>=0){auto d=s.music_selected.duration_ms;snprintf(q.duration,sizeof q.duration,"%lld:%02lld",(long long)d/60000,(long long)d/1000%60);q.progress=int(std::min<int64_t>(100,int64_t(s.music_position_ms)*100/d));}}}
 if(task_present&&(m->island_mask&RIO_ISLAND_TASKS)&&!m->approval_valid){
 for(unsigned n=0;n<m->task_count;n++){const auto&t=m->tasks[n];if(!t.id||!t.title[0])continue;
  if(t.progress>=0&&t.state==RIO_TASK_RUNNING)snprintf(b,sizeof b,"%d%%",t.progress);else snprintf(b,sizeof b,"%s",t.outcome_unconfirmed?"Check":t.state==RIO_TASK_DONE?"Done":t.state==RIO_TASK_FAILED?"Failed":t.state==RIO_TASK_WAITING?"Next":t.state==RIO_TASK_PAUSED?"Paused":"Live");
  uint32_t color=t.outcome_unconfirmed?amber:t.state==RIO_TASK_FAILED?red:t.state==RIO_TASK_WAITING?muted:mint;int priority=t.state==RIO_TASK_FAILED?70:t.state==RIO_TASK_RUNNING?60:t.state==RIO_TASK_WAITING?50:43;add(*i,TASK,priority,color,t.id,0,t.title,t.outcome_unconfirmed?"Outcome unconfirmed":t.subtitle,b);
 }
 }
 if(i->count<12&&(m->island_mask&RIO_ISLAND_WORKOUT)&&m->fitness.state!=RIO_WORKOUT_IDLE){auto&f=m->fitness;const char*title=f.mode==RIO_WORKOUT_RUN?"Outdoor run":f.mode==RIO_WORKOUT_CYCLE?"Cycling":"Walking";if(f.current.distance_valid)snprintf(a,sizeof a,"%.2f km · %u:%02u",f.current.distance_cm/100000.0,f.current.active_seconds/60,f.current.active_seconds%60);else snprintf(a,sizeof a,"%u:%02u active",f.current.active_seconds/60,f.current.active_seconds%60);if(m->local_sensors.valid&RIO_SENSOR_HEART)snprintf(b,sizeof b,"%d",int(std::lround(m->local_sensors.heart_bpm)));else b[0]=0;add(*i,WORKOUT,52,mint,f.current.id,0,title,a,b);
 auto&q=i->item[i->count-1];q.playing=f.state==RIO_WORKOUT_RUNNING;snprintf(q.sub,sizeof q.sub,"%s · %u:%02u active",q.playing?"Running":"Paused",f.current.active_seconds/60,f.current.active_seconds%60);
 if(f.current.distance_valid)snprintf(q.distance,sizeof q.distance,"%.2f",f.current.distance_cm/100000.0);
 if(f.pace_valid)snprintf(q.pace,sizeof q.pace,"%u:%02u",unsigned(f.pace_sec_km/60),unsigned(f.pace_sec_km%60));
 snprintf(q.heart,sizeof q.heart,"%s",b);}
 if(local_charging(*m)){int pct=battery(*m);if(pct>=0)snprintf(b,sizeof b,"%d%%",pct);else b[0]=0;add(*i,CHARGING,40,mint,1,0,"Charging","",b);}
 for(unsigned n=1;n<i->count;n++){Item v=i->item[n];unsigned j=n;while(j&&i->item[j-1].priority<v.priority){i->item[j]=i->item[j-1];--j;}i->item[j]=v;}
 // A single RIO task remains owned by the task island. Higher priority events preempt only on arrival.
 bool onlyTasks=true;for(unsigned n=0;n<i->count;n++)if(i->item[n].kind!=TASK&&i->item[n].kind!=APPROVAL)onlyTasks=false;
 if(m->page!=RIO_HOME||!i->count||onlyTasks){i->shown=false;visible(i->root,false);i->expanded=i->list=false;return {};}
 i->focus=0;if(had&&i->expanded){bool sameItem=false;for(unsigned n=0;n<i->count;n++)if(i->item[n].id==id&&i->item[n].kind==prior){i->focus=n;sameItem=true;break;}if(!sameItem&&!i->list)i->expanded=false;}
 if(i->item[0].kind==ALARM&&(!had||prior!=ALARM||id!=i->item[0].id)){i->focus=0;i->expanded=true;i->list=false;}
 if(i->item[0].kind==CALL&&(!had||prior!=CALL)){i->focus=0;i->expanded=false;i->list=false;}
 if(i->press.op!=Act::None&&!same(i->press,intent(*i,i->press.op,i->press.row)))i->press={};layout(*i);
 return {i->shown,i->expanded,i->count};
}
void rio_smart_island_destroy(RioSmartIsland*i){delete i;}
bool rio_smart_island_turn(RioSmartIsland*i,int delta){if(!i||!i->shown||!i->expanded||!i->count)return false;i->list=true;i->focus=(i->focus+int(i->count)+delta%int(i->count))%i->count;changed(*i);return true;}
bool rio_smart_island_click(RioSmartIsland*i){if(!i||!i->shown||!i->expanded)return false;if(i->list){i->list=false;changed(*i);}else{i->expanded=false;changed(*i);}return true;}
// Persistent category preferences, owner-controlled and local.
namespace {
struct Settings{lv_obj_t* clock{};lv_obj_t* toggle[5]{};RioCallbacks cb{};};
void pref_event(lv_event_t*e){auto*s=(Settings*)lv_event_get_user_data(e);auto*o=lv_event_get_target_obj(e);for(int n=0;n<5;n++)if(o==s->toggle[n])send(s->cb,RIO_ACT_ISLAND_PREF,1u<<n);}
void settings_cleanup(lv_event_t*e){delete (Settings*)lv_event_get_user_data(e);}
}
lv_obj_t* rio_island_settings_create(lv_obj_t*p,const RioModel*m,RioCallbacks cb){auto*s=new(std::nothrow) Settings;if(!s)return nullptr;s->cb=cb;auto*v=box(p,0,0,466,466,0,0);lv_obj_set_user_data(v,s);lv_obj_add_event_cb(v,settings_cleanup,LV_EVENT_DELETE,s);s->clock=label(v,145,20,176,24,&rio_google_sans_20,ink,m?m->time:"--:--",LV_TEXT_ALIGN_CENTER);label(v,145,52,176,24,&rio_google_sans_20,ink,"Island",LV_TEXT_ALIGN_CENTER);const char*names[]={"Music","RIO tasks","Timers & alarms","Workout","Notifications"};const char*icons[]={LV_SYMBOL_AUDIO,LV_SYMBOL_LIST,LV_SYMBOL_BELL,LV_SYMBOL_PLAY,LV_SYMBOL_BELL};uint32_t colors[]={pink,mint,amber,mint,lilac};for(int n=0;n<5;n++){auto*r=box(v,58,86+n*62,350,54,27,0x191A1F);auto*c=box(r,12,12,30,30,15,colors[n]);label(c,0,6,30,20,&lv_font_montserrat_14,0x142027,icons[n],LV_TEXT_ALIGN_CENTER);label(r,54,17,215,25,&rio_google_sans_bold_16,ink,(m&&m->device_profile==RIO_PROFILE_WAVESHARE_146&&n==3)?"Workout · unavailable":names[n]);auto*t=lv_switch_create(r);lv_obj_remove_style_all(t);pos(t,290,14,44,26);lv_obj_set_style_radius(t,13,LV_PART_MAIN);lv_obj_set_style_bg_opa(t,LV_OPA_COVER,LV_PART_MAIN);lv_obj_set_style_bg_color(t,co(0x393A41),LV_PART_MAIN);lv_obj_set_style_bg_color(t,co(mint),LV_PART_MAIN|LV_STATE_CHECKED);lv_obj_set_style_bg_color(t,co(0xFFFFFF),LV_PART_KNOB);lv_obj_set_style_bg_opa(t,LV_OPA_COVER,LV_PART_KNOB);lv_obj_set_style_radius(t,LV_RADIUS_CIRCLE,LV_PART_KNOB);s->toggle[n]=t;if(m&&m->device_profile==RIO_PROFILE_WAVESHARE_146&&n==3)lv_obj_add_state(t,LV_STATE_DISABLED);lv_obj_add_event_cb(t,pref_event,LV_EVENT_VALUE_CHANGED,s);}
 if(m)rio_island_settings_refresh(v,m);return v;}
void rio_island_settings_refresh(lv_obj_t*v,const RioModel*m){if(!v||!m)return;auto*s=(Settings*)lv_obj_get_user_data(v);if(!s)return;text(s->clock,m->time);for(int n=0;n<5;n++){if(m->island_mask&(1u<<n))lv_obj_add_state(s->toggle[n],LV_STATE_CHECKED);else lv_obj_remove_state(s->toggle[n],LV_STATE_CHECKED);}}
