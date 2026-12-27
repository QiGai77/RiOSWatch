#include "rio_ui.h"
#include "rio_theme.h"
#include "rio_task_icons.h"
#include "../assets/rio_font_cjk.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace {
constexpr uint32_t SURFACE=0x292C34, SURFACE_HI=0x353943, TEXT=0xF1F0F6, MUTED=0xB9BBC6, DIM=0x9296A3;
constexpr uint32_t FLOW[]={0xA8C7FA,0xB8ABF1,0xEDB7D7,0xF4CBAA,0xA8DEC9,0xA8C7FA};
constexpr unsigned ROWS=2;
struct TaskView;
enum DrawType { D_RIM, D_TILE, D_PROGRESS, D_RESULT, D_ARROW, D_SHOTS, D_FILES, D_CHEVRON, D_PREV, D_NEXT };
struct DrawCtx { TaskView *view=nullptr; lv_obj_t *obj=nullptr; DrawType type=D_RIM; RioTask task{}; bool working=false,expanded=true,selected=false,pressDown=false;float press=0.f; };
struct TaskIdentity {RioTaskKind kind=RIO_KIND_GENERAL;char title[64]{};};
struct Row {lv_obj_t* card=nullptr;lv_obj_t* type=nullptr;lv_obj_t* title=nullptr;lv_obj_t* state=nullptr;DrawCtx rim{},tile{},progress{},result{},arrow{};uint32_t id=0,pressed=0,pressedEpoch=0;TaskIdentity pressedIdentity{};};
struct Delivery {lv_obj_t* button=nullptr;lv_obj_t* count=nullptr;DrawCtx icon{};RioAction action=RIO_ACT_SHOTS;};
enum class IntentKind:uint8_t {None,Home,Back,Prev,Next,Shots,Files,Resume,Stop};
struct PressIntent {
 lv_obj_t* target=nullptr;IntentKind kind=IntentKind::None;uint32_t epoch=0,id=0;TaskIdentity identity{};
 unsigned page=0;uint8_t state=0,pending=0,count=0;
};
struct HeaderPress {bool valid=false,approval=false,expanded=false;uint32_t epoch=0,id=0;};
struct TaskView {
 lv_obj_t *root=nullptr,*header=nullptr,*headTitle=nullptr,*headCount=nullptr,*headDot=nullptr,*clock=nullptr,*demo=nullptr,*intro=nullptr,*empty=nullptr;
 lv_obj_t *pager=nullptr,*prev=nullptr,*next=nullptr,*back=nullptr,*home=nullptr,*detail=nullptr,*detailType=nullptr,*detailTitle=nullptr,*detailSubtitle=nullptr,*detailState=nullptr,*continueBtn=nullptr,*stopBtn=nullptr,*attachHint=nullptr;
 DrawCtx headerRim{},chevron{},prevIcon{},nextIcon{},backIcon{},detailRim{},detailTile{},detailProgress{},detailResult{};
 Row rows[ROWS];Delivery shots{},files{};RioCallbacks cb{};RioTask task[RIO_MAX_TASKS]{};uint8_t count=0;uint32_t detailId=0,lastModelSelected=0,epoch=0,approvalId=0;PressIntent actionPress{};HeaderPress headerPress{};unsigned page=0;bool expanded=true,demoMode=false,lastDetailOpen=false,hasApproval=false;uint32_t elapsed=0;lv_timer_t* timer=nullptr;
};
const lv_font_t* font(int size){
 switch(size){
#if LV_FONT_MONTSERRAT_28
 case 28:return &lv_font_montserrat_28;
#endif
#if LV_FONT_MONTSERRAT_24
 case 24:return &lv_font_montserrat_24;
#endif
#if LV_FONT_MONTSERRAT_22
 case 22:return &lv_font_montserrat_22;
#endif
#if LV_FONT_MONTSERRAT_20
 case 20:return &lv_font_montserrat_20;
#endif
#if LV_FONT_MONTSERRAT_18
 case 18:return &lv_font_montserrat_18;
#endif
#if LV_FONT_MONTSERRAT_16
 case 16:return &lv_font_montserrat_16;
#endif
#if LV_FONT_MONTSERRAT_14
 case 14:return &lv_font_montserrat_14;
#endif
 default:return LV_FONT_DEFAULT;
 }
}
const lv_font_t* dynamicFont(int size){
 static lv_font_t title=[](){auto f=*font(22);f.fallback=&rio_font_cjk;return f;}();
 static lv_font_t sub=[](){auto f=*font(18);f.fallback=&rio_font_cjk;return f;}();
 return size>=22?&title:&sub;

}
lv_color_t color(uint32_t c){return rio_theme::color(c);}
uint32_t mix(uint32_t a,uint32_t b,float t){
 t=std::max(0.f,std::min(t,1.f));uint32_t out=0;
 for(int shift=0;shift<=16;shift+=8) out|=uint32_t(std::lround(((a>>shift)&255)*(1-t)+((b>>shift)&255)*t))<<shift;
 return out;
}
uint32_t flow(float u,float phase){float p=(u-phase)*5; p-=std::floor(p/5)*5; unsigned i=std::min(4u,unsigned(p));float t=p-i;t=t*t*(3-2*t);return mix(FLOW[i],FLOW[i+1],t);}
bool terminal(RioTaskState s){return s==RIO_TASK_DONE||s==RIO_TASK_FAILED||s==RIO_TASK_CANCELLED;}
const char* status(RioTaskState s){switch(s){case RIO_TASK_RUNNING:return "Working";case RIO_TASK_PAUSED:return "Paused";case RIO_TASK_WAITING:return "Waiting";case RIO_TASK_DONE:return "Complete";case RIO_TASK_FAILED:return "Failed";case RIO_TASK_CANCELLED:return "Cancelled";default:return "Unknown";}}
uint32_t stateColor(RioTaskState s){switch(s){case RIO_TASK_DONE:return 0x9FE6B8;case RIO_TASK_FAILED:return 0xF28B82;case RIO_TASK_WAITING:return 0xFFD387;case RIO_TASK_RUNNING:return 0xB9C8F5;default:return MUTED;}}
unsigned kind(const RioTask& t){return unsigned(t.kind)<TI_COUNT?unsigned(t.kind):0;}
static_assert(int(RIO_KIND_MESSAGE)==int(TI_MESSAGE),"RioTaskKind mapping changed");
void bounds(lv_obj_t* o,int x,int y,int w,int h){lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);}
lv_obj_t* plain(lv_obj_t* p,int x,int y,int w,int h,bool click=false){
 auto o=lv_obj_create(p);lv_obj_remove_style_all(o);bounds(o,x,y,w,h);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);if(click)lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;
}
lv_obj_t* label(lv_obj_t* p,int x,int y,int w,int h,int size,uint32_t c,const char* content,lv_text_align_t align=LV_TEXT_ALIGN_LEFT){
 auto o=lv_label_create(p);lv_obj_remove_style_all(o);bounds(o,x,y,w,h);lv_obj_set_style_text_font(o,font(size),0);lv_obj_set_style_text_color(o,color(c),0);lv_obj_set_style_text_align(o,align,0);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_label_set_text(o,content);return o;
}
void setText(lv_obj_t* l,const char* s){if(std::strcmp(lv_label_get_text(l),s)!=0) lv_label_set_text(l,s);}
void setColor(lv_obj_t* l,uint32_t c){lv_obj_set_style_text_color(l,color(c),0);}
void visible(lv_obj_t* o,bool show){if(show)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
void buttonStyle(lv_obj_t* o,uint32_t bg,int radius=24){lv_obj_set_style_bg_color(o,color(bg),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);lv_obj_set_style_radius(o,radius,0);lv_obj_set_style_bg_color(o,color(mix(bg,TEXT,.16f)),LV_STATE_PRESSED);}
void rect(lv_layer_t* l,int x,int y,int w,int h,int r,uint32_t c,lv_opa_t opa=LV_OPA_COVER){
 if(w<=0||h<=0)return;
 lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=color(c);d.bg_opa=opa;d.radius=std::max(0,r);
 lv_area_t a={x,y,x+w-1,y+h-1};lv_draw_rect(l,&d,&a);
}
void gradRect(lv_layer_t* l,int x,int y,int w,int h,int r,float phase,float fade,uint32_t base=0){
 if(w<=0||h<=0)return;
 lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.radius=r;d.bg_opa=LV_OPA_COVER;d.bg_grad.dir=LV_GRAD_DIR_HOR;
 const int n=std::min(5,int(LV_GRADIENT_MAX_STOPS));d.bg_grad.stops_count=uint8_t(n);
 for(int i=0;i<n;++i){const float u=n>1?float(i)/(n-1):0;d.bg_grad.stops[i].color=color(mix(base,flow(u*.82f,phase),fade));d.bg_grad.stops[i].frac=uint8_t(std::lround(u*255));d.bg_grad.stops[i].opa=LV_OPA_COVER;}
 lv_area_t a={x,y,x+w-1,y+h-1};lv_draw_rect(l,&d,&a);
}
void line(lv_layer_t* l,int x,int y,int x2,int y2,int width,uint32_t c){
 lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);d.color=color(c);d.opa=LV_OPA_COVER;d.width=std::max(1,width);d.p1.x=x;d.p1.y=y;d.p2.x=x2;d.p2.y=y2;d.round_start=d.round_end=1;lv_draw_line(l,&d);
}
void outline(lv_layer_t* l,int x,int y,int w,int h,int radius,uint32_t c,int width=2){
 lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_opa=LV_OPA_TRANSP;d.border_opa=LV_OPA_COVER;d.border_color=color(c);d.border_width=width;d.radius=radius;lv_area_t a={x,y,x+w-1,y+h-1};lv_draw_rect(l,&d,&a);
}
void draw(lv_event_t* e){
 auto* c=static_cast<DrawCtx*>(lv_event_get_user_data(e));auto* l=lv_event_get_layer(e);if(!c||!l||!c->view)return;
 lv_area_t a;lv_obj_get_coords(c->obj,&a);const int x=a.x1,y=a.y1,w=lv_area_get_width(&a),h=lv_area_get_height(&a),cx=x+w/2,cy=y+h/2;
 const float phase=float(c->view->elapsed%3600)/3600.f+float(c->task.id%17)/17.f;
 switch(c->type){
 case D_RIM:{
  int rad=std::min(35,h/2);
  // The animated layer does not change the hit rectangle. Feedback starts immediately
  // on press and eases back on release/loss, including static task cards.
  const uint32_t inner=mix(c->selected?SURFACE_HI:SURFACE,TEXT,.10f*c->press);
  if(c->working){const int inset=c->selected?3:2;gradRect(l,x,y,w,h,rad,phase,c->selected?.85f:.38f,0x242831);rect(l,x+inset,y+inset,w-2*inset,h-2*inset,rad-inset,inner);}
  else if(c->selected){rect(l,x,y,w,h,rad,0xB8C7F9);rect(l,x+3,y+3,w-6,h-6,rad-3,inner);}
  else rect(l,x,y,w,h,rad,inner);
  break;}
 case D_TILE:{
  auto& spec=ti_library[kind(c->task)];const float scale=float(std::min(w,h))/88.f;
  rect(l,x,y,w,h,int(22*scale),spec.color[TI_PANEL]);
  auto sc=[&](int v){return int(std::lround(v*scale));};
  for(unsigned i=0;i<spec.count;++i){auto& g=spec.glyphs[i];uint32_t co=spec.color[g.tone];
   if(g.shape==TI_RECT){const int gw=std::max(1,sc(g.u)),gh=std::max(1,sc(g.v));rect(l,cx+sc(g.x)-gw/2,cy+sc(g.y)-gh/2,gw,gh,std::max(0,sc(g.r)),co);}
   else if(g.shape==TI_DOT){const int r=std::max(1,sc(g.r));rect(l,cx+sc(g.x)-r,cy+sc(g.y)-r,r*2+1,r*2+1,r,co);}
   else line(l,cx+sc(g.x),cy+sc(g.y),cx+sc(g.u),cy+sc(g.v),std::max(1,sc(g.r*2)),co);
  }break;}
 case D_PROGRESS:{
  if(terminal(c->task.state))break;
  const int hh=7,yy=cy-hh/2;rect(l,x,yy,w,hh,4,0x494D58);
  int start=0;int len=0;const int p=c->task.progress;
  if(p<0 && c->working){len=std::min(w,62); const float f=.5f-.5f*std::cos(6.2831853f*phase);start=int((w-len)*f);}
  else if(p>=0)len=int(std::lround(w*std::min(p,100)/100.f));
  if(len>0){if(c->working)gradRect(l,x+start,yy,len,hh,std::min(4,len/2),phase,1.f);else rect(l,x+start,yy,len,hh,std::min(4,len/2),stateColor(c->task.state));}
  break;}
 case D_RESULT:{
  if(!terminal(c->task.state))break;
  uint32_t co=stateColor(c->task.state);rect(l,cx-11,cy-11,22,22,11,mix(SURFACE,co,.22f));
  if(c->task.state==RIO_TASK_DONE){line(l,cx-5,cy,cx-1,cy+4,2,co);line(l,cx-1,cy+4,cx+6,cy-5,2,co);}
  else if(c->task.state==RIO_TASK_FAILED){line(l,cx-5,cy-5,cx+5,cy+5,2,co);line(l,cx-5,cy+5,cx+5,cy-5,2,co);}
  else line(l,cx-5,cy,cx+5,cy,2,co);
  break;}
 case D_SHOTS: {
  const uint32_t co=c->working?TEXT:DIM;outline(l,cx-10,cy-8,20,16,4,co);rect(l,cx-5,cy-11,10,4,2,co);outline(l,cx-4,cy-4,9,9,5,co);break;}
 case D_FILES: {
  const uint32_t co=c->working?TEXT:DIM;outline(l,cx-11,cy-6,22,15,3,co);line(l,cx-10,cy-7,cx-10,cy-10,2,co);line(l,cx-10,cy-10,cx-3,cy-10,2,co);line(l,cx-3,cy-10,cx,cy-6,2,co);break;}
 case D_CHEVRON:{
  int s=c->expanded?-1:1;line(l,cx-5,cy-2*s,cx,cy+3*s,2,MUTED);line(l,cx,cy+3*s,cx+5,cy-2*s,2,MUTED);break;}
 default:{
  int s=c->type==D_PREV?-1:1; const uint32_t co=c->type==D_ARROW?DIM:(c->working?TEXT:0x535762);line(l,cx-3*s,cy-5,cx+3*s,cy,2,co);line(l,cx+3*s,cy,cx-3*s,cy+5,2,co);break;}
 }
}
lv_obj_t* graphic(TaskView* v,DrawCtx& c,lv_obj_t* parent,int x,int y,int w,int h,DrawType t){
 c.view=v;c.type=t;c.obj=plain(parent,x,y,w,h);lv_obj_add_event_cb(c.obj,draw,LV_EVENT_DRAW_MAIN,&c);return c.obj;
}
void invalidate(DrawCtx& c){if(c.obj)lv_obj_invalidate(c.obj);}
void press_feedback(DrawCtx& c,bool down){
 if(c.pressDown==down)return;c.pressDown=down;
 if(down)c.press=std::max(c.press,.48f);invalidate(c);
}
void tick_feedback(DrawCtx& c){
 const float target=c.pressDown?1.f:0.f,delta=target-c.press;
 if(delta==0.f)return;c.press=std::fabs(delta)<.04f?target:c.press+delta*.48f;invalidate(c);
}
void assign(DrawCtx& c,const RioTask& t){c.task=t;c.working=t.state==RIO_TASK_RUNNING;invalidate(c);}
const RioTask* lookup(const TaskView& v,uint32_t id){if(!id)return nullptr;for(unsigned i=0;i<v.count;++i)if(v.task[i].id==id)return &v.task[i];return nullptr;}
unsigned pages(const TaskView& v){return std::max(1u,(unsigned(v.count)+1)/2);}
TaskIdentity task_identity(const RioTask& t){
 TaskIdentity identity{};identity.kind=t.kind;std::snprintf(identity.title,sizeof identity.title,"%s",t.title);return identity;
}
bool same_identity(const TaskIdentity& a,const TaskIdentity& b){return a.kind==b.kind&&!std::strcmp(a.title,b.title);}
HeaderPress header_intent(const TaskView& v){
 return {!v.detailId&&(!v.hasApproval||v.approvalId),v.hasApproval,v.expanded,v.epoch,v.approvalId};
}
bool same_header(const HeaderPress& a,const HeaderPress& b){
 return a.valid&&b.valid&&a.approval==b.approval&&a.expanded==b.expanded&&a.epoch==b.epoch&&a.id==b.id;
}
PressIntent intent(const TaskView& v,lv_obj_t* o){
 PressIntent p{};p.target=o;p.epoch=v.epoch;
 if(!v.detailId){
   if(o==v.home)p.kind=IntentKind::Home;
   else if(v.expanded&&o==v.prev&&v.page){p.kind=IntentKind::Prev;p.page=v.page;}
   else if(v.expanded&&o==v.next&&v.page+1<pages(v)){p.kind=IntentKind::Next;p.page=v.page;}
   return p;
 }
 const auto* t=lookup(v,v.detailId);if(!t)return p;
 p.id=t->id;p.identity=task_identity(*t);
 if(o==v.back)p.kind=IntentKind::Back;
 else if(o==v.shots.button&&t->shots){p.kind=IntentKind::Shots;p.count=t->shots;}
 else if(o==v.files.button&&t->files){p.kind=IntentKind::Files;p.count=t->files;}
 else if(o==v.continueBtn&&t->can_resume&&!t->pending){p.kind=IntentKind::Resume;p.state=uint8_t(t->state);p.pending=t->pending;}
 else if(o==v.stopBtn&&t->can_stop&&!t->pending){p.kind=IntentKind::Stop;p.state=uint8_t(t->state);p.pending=t->pending;}
 return p;
}
bool same_intent(const PressIntent& a,const PressIntent& b){
 return a.kind!=IntentKind::None&&a.target==b.target&&a.kind==b.kind&&a.epoch==b.epoch&&a.id==b.id
  &&same_identity(a.identity,b.identity)&&a.page==b.page&&a.state==b.state&&a.pending==b.pending&&a.count==b.count;
}

bool pointer_inside(lv_obj_t* target){
 auto* indev=lv_indev_active();
 if(!indev||lv_indev_get_type(indev)!=LV_INDEV_TYPE_POINTER)return true;
 lv_point_t p{};lv_area_t a{};lv_indev_get_point(indev,&p);lv_obj_get_coords(target,&a);
 return p.x>=a.x1&&p.x<=a.x2&&p.y>=a.y1&&p.y<=a.y2;
}
void dispatch(TaskView& v,RioAction a,uint32_t id=0){auto cb=v.cb;if(cb.dispatch)cb.dispatch(a,id,cb.ctx);}
void layout(TaskView& v){
 const RioTask* sel=lookup(v,v.detailId);if(!sel)v.detailId=0;
 const bool detail=sel!=nullptr;v.page=std::min(v.page,pages(v)-1);
 // Fail closed if live state changes halfway through a touch. A second tap
 // is required for a new stop/resume target, proposal, session or pager.
 if(v.actionPress.kind!=IntentKind::None&&!same_intent(v.actionPress,intent(v,v.actionPress.target)))v.actionPress={};
 if(v.headerPress.valid&&!same_header(v.headerPress,header_intent(v))){v.headerPress={};press_feedback(v.headerRim,false);}
 unsigned active=0;for(unsigned i=0;i<v.count;++i)if(v.task[i].state==RIO_TASK_RUNNING||v.task[i].state==RIO_TASK_WAITING)++active;
 char buf[32];std::snprintf(buf,sizeof(buf),"%u active",active);
 setText(v.headCount,v.hasApproval?"Review":buf);setColor(v.headCount,v.hasApproval?0xFFD39C:MUTED);v.headerRim.working=active>0;invalidate(v.headerRim);v.chevron.expanded=v.expanded;invalidate(v.chevron);
 lv_obj_set_style_bg_color(v.headDot,color(active?0xB8C6FF:0x727786),0);
 visible(v.demo,v.demoMode);visible(v.header,!detail);visible(v.home,!detail);visible(v.back,detail);visible(v.detail,detail);
 if(!detail){bounds(v.header,96,v.expanded?58:198,274,62);visible(v.intro,!v.expanded);visible(v.empty,v.expanded&&v.count==0);visible(v.pager,v.expanded&&pages(v)>1);}
 else{visible(v.intro,false);visible(v.empty,false);visible(v.pager,false);}
 for(unsigned j=0;j<ROWS;++j){
  Row& row=v.rows[j];unsigned i=v.page*2+j;bool show=!detail&&v.expanded&&i<v.count;
  visible(row.card,show);const uint32_t old=row.id;row.id=show?v.task[i].id:0;
  if(old!=row.id||(row.pressed&&(!show||row.pressedEpoch!=v.epoch||!same_identity(row.pressedIdentity,task_identity(v.task[i]))))){
   row.pressed=0;press_feedback(row.rim,false);
  }
  if(!show)continue;
  const RioTask& t=v.task[i];auto& spec=ti_library[kind(t)];
  row.rim.selected=t.id==v.lastModelSelected;assign(row.rim,t);assign(row.tile,t);assign(row.progress,t);assign(row.result,t);
  setText(row.type,spec.label);setColor(row.type,spec.color[TI_ACCENT]);setText(row.title,t.title);setText(row.state,t.pending==1?"Resume requested":t.pending==2?"Stop requested":status(t.state));setColor(row.state,stateColor(t.state));
 }
 std::snprintf(buf,sizeof(buf),"%u / %u",v.page+1,pages(v));setText(lv_obj_get_child(v.pager,0),buf);
 v.prevIcon.working=v.page>0;v.nextIcon.working=v.page+1<pages(v);invalidate(v.prevIcon);invalidate(v.nextIcon);
 if(v.prevIcon.working)lv_obj_add_flag(v.prev,LV_OBJ_FLAG_CLICKABLE);else lv_obj_remove_flag(v.prev,LV_OBJ_FLAG_CLICKABLE);
 if(v.nextIcon.working)lv_obj_add_flag(v.next,LV_OBJ_FLAG_CLICKABLE);else lv_obj_remove_flag(v.next,LV_OBJ_FLAG_CLICKABLE);
 if(!sel){visible(v.continueBtn,false);visible(v.stopBtn,false);return;}
 auto& spec=ti_library[kind(*sel)];assign(v.detailRim,*sel);assign(v.detailTile,*sel);assign(v.detailProgress,*sel);assign(v.detailResult,*sel);
 setText(v.detailType,spec.label);setColor(v.detailType,spec.color[TI_ACCENT]);setText(v.detailTitle,sel->title);setText(v.detailSubtitle,sel->subtitle[0]?sel->subtitle:"");setText(v.detailState,sel->pending==1?"Resume requested":sel->pending==2?"Stop requested":status(sel->state));setColor(v.detailState,stateColor(sel->state));
 auto count=[&](Delivery& d,uint8_t n){std::snprintf(buf,sizeof(buf),"%u",unsigned(n));setText(d.count,buf);d.icon.working=n>0;setColor(d.count,n?TEXT:DIM);invalidate(d.icon);if(n)lv_obj_add_flag(d.button,LV_OBJ_FLAG_CLICKABLE);else lv_obj_remove_flag(d.button,LV_OBJ_FLAG_CLICKABLE);};
 count(v.shots,sel->shots);count(v.files,sel->files);
 visible(v.attachHint,sel->shots==0&&sel->files==0);visible(v.continueBtn,sel->can_resume&&!sel->pending);visible(v.stopBtn,sel->can_stop&&!sel->pending);
 if(sel->can_resume&&!sel->can_stop)bounds(v.continueBtn,160,366,146,50);
 else if(!sel->can_resume&&sel->can_stop)bounds(v.stopBtn,160,366,146,50);
 else{bounds(v.continueBtn,95,366,132,50);bounds(v.stopBtn,239,366,132,50);}
 lv_obj_set_width(lv_obj_get_child(v.continueBtn,0),sel->can_resume&&!sel->can_stop?146:132);lv_obj_set_width(lv_obj_get_child(v.stopBtn,0),!sel->can_resume&&sel->can_stop?146:132);
}
void timer(lv_timer_t* t){
 auto& v=*static_cast<TaskView*>(lv_timer_get_user_data(t));v.elapsed=lv_tick_get();tick_feedback(v.headerRim);for(auto& row:v.rows)tick_feedback(row.rim);if(v.headerRim.working&&!v.detailId)invalidate(v.headerRim);
 if(v.detailId){if(v.detailRim.working){invalidate(v.detailRim);invalidate(v.detailProgress);}}
 else if(v.expanded){for(auto& r:v.rows)if(r.id&&r.rim.working){invalidate(r.rim);invalidate(r.progress);}}
}
void headerEvent(lv_event_t* e){
 auto& v=*static_cast<TaskView*>(lv_event_get_user_data(e));const auto code=lv_event_get_code(e);
 if(code==LV_EVENT_PRESSED){v.headerPress=header_intent(v);press_feedback(v.headerRim,v.headerPress.valid);return;}
 if(code==LV_EVENT_PRESS_LOST||(code==LV_EVENT_PRESSING&&!pointer_inside(v.header))){v.headerPress={};press_feedback(v.headerRim,false);return;}
 if(code==LV_EVENT_RELEASED){press_feedback(v.headerRim,false);return;}
 if(code!=LV_EVENT_CLICKED)return;
 const auto captured=v.headerPress;v.headerPress={};press_feedback(v.headerRim,false);
 if(!pointer_inside(v.header)||!same_header(captured,header_intent(v)))return;
 if(captured.approval){dispatch(v,RIO_ACT_APPROVAL_VIEW,captured.id);return;}
 v.expanded=!v.expanded;layout(v);
}
void rowEvent(lv_event_t* e){
 auto& v=*static_cast<TaskView*>(lv_event_get_user_data(e));auto target=lv_event_get_target_obj(e);
 for(auto& row:v.rows)if(row.card==target){const auto code=lv_event_get_code(e);
  if(code==LV_EVENT_PRESSED){
   auto* t=lookup(v,row.id);row.pressed=t?t->id:0;row.pressedEpoch=v.epoch;row.pressedIdentity=t?task_identity(*t):TaskIdentity{};
   press_feedback(row.rim,row.pressed!=0);
  }
  else if(code==LV_EVENT_PRESS_LOST||(code==LV_EVENT_PRESSING&&!pointer_inside(row.card))){row.pressed=0;press_feedback(row.rim,false);}
  else if(code==LV_EVENT_RELEASED)press_feedback(row.rim,false);
  else if(code==LV_EVENT_CLICKED){
   const uint32_t id=row.pressed;row.pressed=0;press_feedback(row.rim,false);
   const auto* t=lookup(v,id);
   if(!pointer_inside(row.card)||!t||id!=row.id||row.pressedEpoch!=v.epoch||!same_identity(row.pressedIdentity,task_identity(*t)))return;
   v.detailId=id;layout(v);dispatch(v,RIO_ACT_SELECT_TASK,id);
  }
  return;
 }
}
void actionEvent(lv_event_t* e){
 auto& v=*static_cast<TaskView*>(lv_event_get_user_data(e));auto o=lv_event_get_target_obj(e);const auto code=lv_event_get_code(e);
 if(code==LV_EVENT_PRESSED){v.actionPress=intent(v,o);return;}
 if(code==LV_EVENT_PRESS_LOST||(code==LV_EVENT_PRESSING&&!pointer_inside(o))){v.actionPress={};return;}
 if(code!=LV_EVENT_CLICKED)return;
 auto captured=v.actionPress;v.actionPress={};
 if(!pointer_inside(o)||!same_intent(captured,intent(v,o)))return;
 switch(captured.kind){
 case IntentKind::Home:dispatch(v,RIO_ACT_HOME);break;
 case IntentKind::Back:v.detailId=0;v.expanded=true;layout(v);dispatch(v,RIO_ACT_SELECT_TASK,0);break;
 case IntentKind::Prev:--v.page;layout(v);break;
 case IntentKind::Next:++v.page;layout(v);break;
 case IntentKind::Shots:dispatch(v,RIO_ACT_SHOTS,captured.id);break;
 case IntentKind::Files:dispatch(v,RIO_ACT_FILES,captured.id);break;
 case IntentKind::Resume:dispatch(v,RIO_ACT_CONTINUE,captured.id);break;
 case IntentKind::Stop:dispatch(v,RIO_ACT_STOP,captured.id);break;
 default:break;
 }
}
void addAction(lv_obj_t* o,TaskView& v){
 lv_obj_add_event_cb(o,actionEvent,LV_EVENT_PRESSED,&v);
 lv_obj_add_event_cb(o,actionEvent,LV_EVENT_PRESSING,&v);
 lv_obj_add_event_cb(o,actionEvent,LV_EVENT_PRESS_LOST,&v);
 lv_obj_add_event_cb(o,actionEvent,LV_EVENT_CLICKED,&v);
}
void onDelete(lv_event_t* e){auto* v=static_cast<TaskView*>(lv_event_get_user_data(e));if(v->timer)lv_timer_delete(v->timer);delete v;}
void gesture(lv_event_t* e){
 auto& v=*static_cast<TaskView*>(lv_event_get_user_data(e));if(v.detailId||!v.expanded)return;auto* indev=lv_indev_active();if(!indev)return;const lv_dir_t d=lv_indev_get_gesture_dir(indev);
 if(d==LV_DIR_LEFT&&v.page+1<pages(v)){++v.page;layout(v);}else if(d==LV_DIR_RIGHT&&v.page){--v.page;layout(v);}
}
void createRow(TaskView& v,Row& row,unsigned i){
 row.card=plain(v.root,65,132+120*int(i),336,108,true);
 graphic(&v,row.rim,row.card,0,0,336,108,D_RIM);graphic(&v,row.tile,row.card,12,12,84,84,D_TILE);
 row.type=label(row.card,108,11,194,22,16,MUTED,"Task");
 row.title=label(row.card,108,33,197,28,22,TEXT,"");lv_obj_set_style_text_font(row.title,dynamicFont(22),0);
 row.state=label(row.card,108,64,179,23,18,MUTED,"");
 graphic(&v,row.progress,row.card,108,88,206,12,D_PROGRESS);graphic(&v,row.result,row.card,292,73,32,32,D_RESULT);
 graphic(&v,row.arrow,row.card,306,35,20,24,D_ARROW);
 lv_obj_add_event_cb(row.card,rowEvent,LV_EVENT_PRESSED,&v);lv_obj_add_event_cb(row.card,rowEvent,LV_EVENT_PRESSING,&v);lv_obj_add_event_cb(row.card,rowEvent,LV_EVENT_PRESS_LOST,&v);lv_obj_add_event_cb(row.card,rowEvent,LV_EVENT_RELEASED,&v);lv_obj_add_event_cb(row.card,rowEvent,LV_EVENT_CLICKED,&v);
}
void delivery(TaskView& v,Delivery& d,lv_obj_t* p,int x,int y,DrawType type,RioAction action){
 d.action=action;d.button=plain(p,x,y,68,48,true);buttonStyle(d.button,0x363A44,24);
 graphic(&v,d.icon,d.button,8,10,27,27,type);d.count=label(d.button,37,11,27,26,18,DIM,"0",LV_TEXT_ALIGN_CENTER);addAction(d.button,v);
}
}
extern "C" lv_obj_t* rio_tasks_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks){
 auto* v=new(std::nothrow) TaskView;if(!v)return nullptr;v->cb=callbacks;v->detailId=0;v->lastModelSelected=0;v->lastDetailOpen=false;
 v->root=plain(parent,0,0,RIO_W,RIO_H);lv_obj_set_user_data(v->root,v);lv_obj_set_style_bg_color(v->root,color(0x000000),0);lv_obj_set_style_bg_opa(v->root,LV_OPA_COVER,0);
 lv_obj_add_event_cb(v->root,onDelete,LV_EVENT_DELETE,v);lv_obj_add_event_cb(v->root,gesture,LV_EVENT_GESTURE,v);
 v->clock=label(v->root,153,12,160,28,20,MUTED,"--:--",LV_TEXT_ALIGN_CENTER);
 v->demo=label(v->root,185,38,96,19,14,0xE5C47C,"DEMO",LV_TEXT_ALIGN_CENTER);
 v->header=plain(v->root,96,58,274,62,true);graphic(v,v->headerRim,v->header,0,0,274,62,D_RIM);
 v->headDot=plain(v->header,20,26,10,10);buttonStyle(v->headDot,0xB8C6FF,5);
 v->headTitle=label(v->header,42,16,111,32,24,TEXT,"Tasks");
 v->headCount=label(v->header,151,21,91,25,18,MUTED,"0 active",LV_TEXT_ALIGN_CENTER);
 graphic(v,v->chevron,v->header,244,17,23,28,D_CHEVRON);lv_obj_add_event_cb(v->header,headerEvent,LV_EVENT_PRESSED,v);lv_obj_add_event_cb(v->header,headerEvent,LV_EVENT_PRESSING,v);lv_obj_add_event_cb(v->header,headerEvent,LV_EVENT_PRESS_LOST,v);lv_obj_add_event_cb(v->header,headerEvent,LV_EVENT_RELEASED,v);lv_obj_add_event_cb(v->header,headerEvent,LV_EVENT_CLICKED,v);
 v->home=plain(v->root,48,65,48,48,true);buttonStyle(v->home,0x292C34,24);graphic(v,v->backIcon,v->home,0,0,48,48,D_PREV);v->backIcon.working=true;addAction(v->home,*v);
 v->intro=label(v->root,99,270,268,46,18,MUTED,"Tap to show tasks",LV_TEXT_ALIGN_CENTER);
 v->empty=label(v->root,78,203,310,76,20,MUTED,"No tasks yet\nAsk RIO to get started",LV_TEXT_ALIGN_CENTER);
 for(unsigned i=0;i<ROWS;++i)createRow(*v,v->rows[i],i);
 v->pager=plain(v->root,111,372,244,52);
 label(v->pager,80,13,84,24,16,MUTED,"1 / 1",LV_TEXT_ALIGN_CENTER);
 v->prev=plain(v->pager,20,0,52,52,true);graphic(v,v->prevIcon,v->prev,0,0,52,52,D_PREV);buttonStyle(v->prev,0x292C34,26);addAction(v->prev,*v);
 v->next=plain(v->pager,172,0,52,52,true);graphic(v,v->nextIcon,v->next,0,0,52,52,D_NEXT);buttonStyle(v->next,0x292C34,26);addAction(v->next,*v);
 v->back=plain(v->root,92,66,282,48,true);buttonStyle(v->back,0x292C34);label(v->back,44,11,200,30,22,TEXT,"Tasks",LV_TEXT_ALIGN_CENTER);
 label(v->back,17,8,30,34,24,MUTED,LV_SYMBOL_LEFT);addAction(v->back,*v);
 v->detail=plain(v->root,71,125,324,230);graphic(v,v->detailRim,v->detail,0,0,324,230,D_RIM);
 graphic(v,v->detailTile,v->detail,15,16,90,90,D_TILE);v->detailType=label(v->detail,119,18,190,22,16,MUTED,"Task");
 v->detailTitle=label(v->detail,119,41,190,28,22,TEXT,"");lv_label_set_long_mode(v->detailTitle,LV_LABEL_LONG_MODE_DOTS);lv_obj_set_style_text_font(v->detailTitle,dynamicFont(22),0); // bounded box, status separate
 v->detailSubtitle=label(v->detail,18,116,288,48,18,MUTED,"");lv_label_set_long_mode(v->detailSubtitle,LV_LABEL_LONG_MODE_DOTS);lv_obj_set_style_text_font(v->detailSubtitle,dynamicFont(18),0);
 v->detailState=label(v->detail,119,76,177,22,16,MUTED,"");
 delivery(*v,v->shots,v->detail,18,165,D_SHOTS,RIO_ACT_SHOTS);delivery(*v,v->files,v->detail,94,165,D_FILES,RIO_ACT_FILES);
 v->attachHint=label(v->detail,171,173,135,22,14,DIM,"No attachments");
 graphic(v,v->detailProgress,v->detail,173,198,132,14,D_PROGRESS);graphic(v,v->detailResult,v->detail,278,190,34,34,D_RESULT);
 v->continueBtn=plain(v->root,95,366,132,50,true);buttonStyle(v->continueBtn,0xB8C7F9,25);label(v->continueBtn,0,12,132,27,20,0x26314A,"Continue",LV_TEXT_ALIGN_CENTER);addAction(v->continueBtn,*v);
 v->stopBtn=plain(v->root,239,366,132,50,true);buttonStyle(v->stopBtn,0x49383C,25);label(v->stopBtn,0,12,132,27,20,0xF0B2B5,"Stop",LV_TEXT_ALIGN_CENTER);addAction(v->stopBtn,*v);
 v->timer=lv_timer_create(timer,50,v);rio_tasks_refresh(v->root,model);return v->root;
}
extern "C" void rio_tasks_refresh(lv_obj_t* view,const RioModel* model){
 if(!view||!model)return;
 auto& v=*static_cast<TaskView*>(lv_obj_get_user_data(view));v.demoMode=model->demo;setText(v.clock,model->time[0]?model->time:"--:--");v.hasApproval=model->approval_valid;v.approvalId=v.hasApproval?model->approval.id:0;v.epoch=model->service_epoch;bool selectedVisible=false;for(unsigned i=v.page*ROWS;i<v.count&&i<(v.page+1)*ROWS;++i)if(v.task[i].id==v.lastModelSelected)selectedVisible=true;const bool selectionChanged=model->selected_task!=v.lastModelSelected||model->task_detail_open!=v.lastDetailOpen;v.lastModelSelected=model->selected_task;v.lastDetailOpen=model->task_detail_open;v.detailId=model->task_detail_open?model->selected_task:0;v.count=0;
 for(unsigned i=0;i<std::min(unsigned(model->task_count),unsigned(RIO_MAX_TASKS));++i){const auto& t=model->tasks[i];if(!t.id||lookup(v,t.id))continue;auto& out=v.task[v.count++];out=t;out.title[sizeof(out.title)-1]=0;out.subtitle[sizeof(out.subtitle)-1]=0;if(out.progress< -1)out.progress=-1;if(out.progress>100)out.progress=100;}
 if((selectionChanged||selectedVisible)&&!model->task_detail_open&&model->selected_task){for(unsigned i=0;i<v.count;++i)if(v.task[i].id==model->selected_task){v.page=i/ROWS;if(selectionChanged)v.expanded=true;break;}}
 layout(v);
}









