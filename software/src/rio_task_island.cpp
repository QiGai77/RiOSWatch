#include "rio_ui_i18n.h"
#include "rio_task_island.h"
#include "rio_glass.h"
#if __has_include("src/misc/lv_text_private.h")
#include "src/misc/lv_text_private.h"
#else
#include "misc/lv_text_private.h"
#endif
#include "rio_app.h"
#include "rio_theme.h"
#include "../assets/rio_font_cjk.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <new>
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)
namespace {
constexpr uint32_t ink=0xE8E7ED,muted=0xA3A5AF,surface=0x202126,mint=0xA4DCC5,amber=0xFFD39C,red=0xF28B82,blue=0xA8C7FA;
enum class Op:uint8_t{None,Toggle,Next,Open,Stop,Approve,Reject,Dismiss,Retry,Shots,Files,Fold,Row,PagePrev,PageNext};
struct Press{Op op=Op::None;uint32_t epoch=0,id=0;uint8_t state=0,pending=0;char title[160]{};lv_point_t start{};};
struct Action{struct RioIsland* owner=nullptr;Op op=Op::None;lv_obj_t* obj=nullptr;unsigned row=0;};
struct TaskRow{lv_obj_t*box{},*icon{},*ring{},*glyph{},*title{},*sub{},*status{},*track{},*fill{};uint32_t id=0;bool approval=false;};
lv_color_t co(uint32_t x){return rio_theme::color(x);}
void visible(lv_obj_t* o,bool on){if(on)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
void pos(lv_obj_t* o,int x,int y,int w,int h){lv_obj_align(o,LV_ALIGN_TOP_LEFT,x,y);lv_obj_set_size(o,w,h);}
lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,int radius,uint32_t c,lv_opa_t opacity=LV_OPA_COVER){
 auto*o=lv_obj_create(p);lv_obj_remove_style_all(o);pos(o,x,y,w,h);lv_obj_set_style_radius(o,radius,0);lv_obj_set_style_bg_color(o,co(c),0);lv_obj_set_style_bg_opa(o,opacity,0);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));return o;
}
const lv_font_t* latin(const lv_font_t* f){static lv_font_t bold=rio_google_sans_bold_16,regular=rio_google_sans_14,mid=rio_google_sans_16;bold.fallback=regular.fallback=mid.fallback=&rio_font_cjk;return f==&rio_google_sans_bold_16?&bold:f==&rio_google_sans_14?&regular:f==&rio_google_sans_16?&mid:f;}
lv_obj_t* label(lv_obj_t* p,int x,int y,int w,int h,const lv_font_t* f,uint32_t c,const char* str,lv_text_align_t align=LV_TEXT_ALIGN_LEFT){auto*o=lv_label_create(p);lv_obj_remove_style_all(o);pos(o,x,y,w,h);lv_obj_set_style_text_font(o,latin(f),0);lv_obj_set_style_text_color(o,co(c),0);lv_obj_set_style_text_align(o,align,0);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);lv_label_set_text(o,rio_ui_i18n::caption(str));lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;}
void text(lv_obj_t* o,const char* s){if(strcmp(lv_label_get_text(o),s))lv_label_set_text(o,s);}
void fg(lv_obj_t*o,uint32_t c){lv_obj_set_style_text_color(o,co(c),0);}
void bg(lv_obj_t*o,uint32_t c){lv_obj_set_style_bg_color(o,co(c),0);}
void outline(lv_obj_t* o,uint32_t c,int n=1){lv_obj_set_style_border_width(o,n,0);lv_obj_set_style_border_color(o,co(c),0);lv_obj_set_style_border_opa(o,LV_OPA_COVER,0);}
void ring(lv_obj_t* o,int value,uint32_t col){lv_arc_set_value(o,std::max(0,std::min(value,100)));lv_obj_set_style_arc_color(o,co(col),LV_PART_INDICATOR);}
lv_obj_t* arc(lv_obj_t* p,int x,int y,int s,int width){auto*o=lv_arc_create(p);lv_obj_remove_style_all(o);pos(o,x,y,s,s);lv_arc_set_bg_angles(o,0,360);lv_arc_set_rotation(o,270);lv_arc_set_range(o,0,100);lv_obj_set_style_arc_width(o,width,LV_PART_MAIN);lv_obj_set_style_arc_width(o,width,LV_PART_INDICATOR);lv_obj_set_style_arc_color(o,co(0x303239),LV_PART_MAIN);lv_obj_set_style_arc_opa(o,LV_OPA_COVER,LV_PART_MAIN);lv_obj_set_style_arc_rounded(o,true,LV_PART_INDICATOR);lv_obj_remove_style(o,nullptr,LV_PART_KNOB);lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));return o;}
bool live(RioTaskState s){return s==RIO_TASK_RUNNING||s==RIO_TASK_WAITING||s==RIO_TASK_PAUSED;}
uint32_t accent(const RioTask*t){if(!t)return blue;if(t->outcome_unconfirmed)return amber;switch(t->state){case RIO_TASK_DONE:return mint;case RIO_TASK_FAILED:return red;case RIO_TASK_CANCELLED:return muted;case RIO_TASK_WAITING:return muted;case RIO_TASK_PAUSED:return amber;default:return t->kind==RIO_KIND_CODE?mint:blue;}}
const char* kind(RioTaskKind k){switch(k){case RIO_KIND_CODE:return "Code";case RIO_KIND_PCB:return "PCB design";case RIO_KIND_PDF:return "PDF";case RIO_KIND_WORD:return "Document";case RIO_KIND_SHEET:return "Spreadsheet";case RIO_KIND_COMPUTER:return "Computer";case RIO_KIND_PHONE:return "Phone";default:return "Task";}}
const char* glyph(const RioTask*t){if(!t)return LV_SYMBOL_LIST;if(t->outcome_unconfirmed)return "?";switch(t->state){case RIO_TASK_DONE:return LV_SYMBOL_OK;case RIO_TASK_FAILED:return LV_SYMBOL_CLOSE;case RIO_TASK_CANCELLED:return LV_SYMBOL_MINUS;case RIO_TASK_WAITING:return LV_SYMBOL_BELL;case RIO_TASK_PAUSED:return LV_SYMBOL_PAUSE;default:return t->kind==RIO_KIND_CODE?"<>":LV_SYMBOL_SETTINGS;}}
}
struct RioIsland{
 lv_obj_t *root{},*pill{},*small{},*pillRing{},*pillGlyph{},*pillTitle{},*pillValue{},*smallRing{},*smallGlyph{},*scrim{},*card{},*cardIcon{},*cardGlyph{},*cardRing{},*heading{},*subtitle{},*value{},*slot[6]{},*message{},*messageText{},*cta[2]{},*ctaText[2]{},*ctaGlyph[2]{},*fold{},*fileFan{},*fileCards[2]{},*fileText[2]{},*fileGlyph[2]{},*approvalBar{},*approvalFill{},*chips[2]{},*chipText[2]{};
 lv_obj_t*listTitle{},*listHint{},*listPrev{},*listNext{},*listEmpty{};unsigned listStart=0,listTotal=0;bool listFollow=false;TaskRow rows[4]{};Action click[20]{};unsigned nclick=0;RioCallbacks cb{};void(*changed)(void*)=nullptr;void*ctx=nullptr;RioTask tasks[RIO_MAX_TASKS]{};unsigned count=0;RioApproval approval{};bool hasApproval=false,approvalPending=false,expanded=false,initialized=false,shown=false,taskPage=false,taskDetail=false,listApproval=false;uint32_t epoch=0,focus=0,dismissed=0,lastSelected=0;unsigned active=0,failed=0;Press press{};lv_timer_t*timer=nullptr;
};
namespace {
const RioTask* find(const RioIsland&i,uint32_t id){for(unsigned n=0;n<i.count;n++)if(i.tasks[n].id==id)return &i.tasks[n];return nullptr;}
const RioTask* focused(const RioIsland&i){return find(i,i.focus);}
uint32_t default_focus(RioIsland&i){for(auto st:{RIO_TASK_RUNNING,RIO_TASK_PAUSED,RIO_TASK_WAITING,RIO_TASK_FAILED,RIO_TASK_DONE,RIO_TASK_CANCELLED})for(unsigned n=0;n<i.count;n++)if(i.tasks[n].state==st&&i.tasks[n].id!=i.dismissed)return i.tasks[n].id;return 0;}
const RioTask* other(const RioIsland&i){for(unsigned n=0;n<i.count;n++)if(i.tasks[n].id!=i.focus&&live(i.tasks[n].state))return &i.tasks[n];return nullptr;}
void send(RioIsland&i,RioAction a,uint32_t id=0){if(i.cb.dispatch)i.cb.dispatch(a,id,i.cb.ctx);}
Press intent(RioIsland&i,Op op,unsigned row=0){Press p{};p.op=op;p.epoch=i.epoch;auto*t=focused(i);if(op==Op::Row){if(row>=4||!i.rows[row].id)return {};auto&r=i.rows[row];if(r.approval){if(!i.listApproval||i.approval.id!=r.id)return {};p.id=r.id;p.state=255;p.pending=i.approvalPending;snprintf(p.title,sizeof p.title,"%s|%s",i.approval.action,i.approval.scope);}else if(auto*q=find(i,r.id)){p.id=q->id;p.state=uint8_t(q->state);p.pending=q->pending;snprintf(p.title,sizeof p.title,"%s",q->title);}else return {};return p;}if(i.hasApproval){p.id=i.approval.id;p.state=255;p.pending=i.approvalPending;snprintf(p.title,sizeof p.title,"%s|%s",i.approval.action,i.approval.scope);}
 else if(t){p.id=t->id;p.state=uint8_t(t->state);p.pending=t->pending;snprintf(p.title,sizeof p.title,"%s",t->title);}
 if(op==Op::Retry&&(!t||t->outcome_unconfirmed))p.op=Op::None;
 if(op==Op::Stop&&(!t||t->pending||!(t->can_stop||t->can_resume)))p.op=Op::None;
 if((op==Op::Approve||op==Op::Reject)&&(!i.hasApproval||i.approvalPending||!i.approval.expires_in_ms))p.op=Op::None;
 if(op==Op::Files&&(!t||!t->files))p.op=Op::None;if(op==Op::Shots&&(!t||!t->shots))p.op=Op::None;
 return p;}
bool same(const Press&a,const Press&b){return a.op!=Op::None&&a.op==b.op&&a.epoch==b.epoch&&a.id==b.id&&a.state==b.state&&a.pending==b.pending&&!strcmp(a.title,b.title);}
void layout(RioIsland&);
void changed(RioIsland&i){layout(i);if(i.changed)i.changed(i.ctx);}
void do_action(RioIsland&i,Op op){auto*t=focused(i);uint32_t id=t?t->id:0;switch(op){
 case Op::PagePrev:if(i.listStart>=4)i.listStart-=4;changed(i);break;
 case Op::PageNext:if(i.listStart+4<i.listTotal)i.listStart+=4;changed(i);break;
 case Op::Toggle:if(i.taskPage&&i.taskDetail){send(i,RIO_ACT_SELECT_TASK,0);break;}i.expanded=!i.expanded;changed(i);break;
 case Op::Fold:if(i.taskPage){send(i,RIO_ACT_SELECT_TASK,0);break;}i.expanded=false;changed(i);break;
 case Op::Next:if(auto*n=other(i)){i.focus=n->id;}else if(i.count){unsigned idx=0;for(unsigned k=0;k<i.count;k++)if(i.tasks[k].id==i.focus)idx=k;i.focus=i.tasks[(idx+1)%i.count].id;}i.expanded=false;changed(i);break;
 case Op::Open:if(!id)break;if(i.taskPage){if(t->files){send(i,RIO_ACT_SELECT_TASK,id);send(i,RIO_ACT_FILES,id);}else if(t->shots){send(i,RIO_ACT_SELECT_TASK,id);send(i,RIO_ACT_SHOTS,id);}else{i.expanded=true;changed(i);}}else{send(i,RIO_ACT_TASKS);send(i,RIO_ACT_SELECT_TASK,id);}break;
 case Op::Stop:if(id){send(i,RIO_ACT_SELECT_TASK,id);send(i,t->state==RIO_TASK_PAUSED&&t->can_resume?RIO_ACT_CONTINUE:RIO_ACT_STOP,id);}break;
 case Op::Approve:send(i,RIO_ACT_APPROVAL_VIEW,i.approval.id);break; // Exact-scope verification remains authoritative.
 case Op::Reject:send(i,RIO_ACT_ISLAND_REJECT,i.approval.id);break;
 case Op::Dismiss:if(i.taskPage){send(i,RIO_ACT_SELECT_TASK,0);break;}i.dismissed=id;i.focus=default_focus(i);i.expanded=false;changed(i);break;
 case Op::Retry:if(id&&!t->outcome_unconfirmed)send(i,RIO_ACT_TASK_RETRY_DRAFT,id);break;
 case Op::Shots:if(id){send(i,RIO_ACT_SELECT_TASK,id);send(i,RIO_ACT_SHOTS,id);}break;
 case Op::Files:if(id){send(i,RIO_ACT_SELECT_TASK,id);send(i,RIO_ACT_FILES,id);}break;
 default:break;}}
void event(lv_event_t* e){auto c=lv_event_get_code(e);if(c!=LV_EVENT_PRESSED&&c!=LV_EVENT_PRESS_LOST&&c!=LV_EVENT_RELEASED)return;auto*a=(Action*)lv_event_get_user_data(e);if(!a||!a->owner)return;auto&i=*a->owner;
 if(c==LV_EVENT_PRESSED){i.press=intent(i,a->op,a->row);if(auto*ind=lv_indev_active())lv_indev_get_point(ind,&i.press.start);}
 else if(c==LV_EVENT_PRESS_LOST){i.press={};}
 else if(c==LV_EVENT_RELEASED){auto p=i.press;i.press={};auto now=intent(i,a->op,a->row);if(!same(p,now))return;lv_point_t end=p.start;if(auto*ind=lv_indev_active())lv_indev_get_point(ind,&end);lv_area_t area;lv_obj_get_coords(a->obj,&area);
 if(i.taskPage&&!i.taskDetail&&a->op==Op::Row&&abs(end.y-p.start.y)>38){do_action(i,end.y<p.start.y?Op::PageNext:Op::PagePrev);return;}
 if(i.expanded&&p.start.y-end.y>34){do_action(i,Op::Fold);return;}
 if(end.x<area.x1||end.x>area.x2||end.y<area.y1||end.y>area.y2)return;
 if(abs(end.x-p.start.x)>30&&a->op==Op::Toggle){do_action(i,Op::Next);return;}
 if(abs(end.x-p.start.x)>30||abs(end.y-p.start.y)>30)return;
 if(a->op==Op::Row){if(p.state==255)send(i,RIO_ACT_APPROVAL_VIEW,p.id);else send(i,RIO_ACT_SELECT_TASK,p.id);}else do_action(i,a->op);}
}
void bind(RioIsland&i,lv_obj_t*o,Op op,unsigned row=0){if(i.nclick>=sizeof i.click/sizeof i.click[0])return;auto&a=i.click[i.nclick++];a={&i,op,o,row};lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);if(op==Op::Row)lv_obj_add_flag(o,LV_OBJ_FLAG_PRESS_LOCK);for(auto c:{LV_EVENT_PRESSED,LV_EVENT_PRESS_LOST,LV_EVENT_RELEASED})lv_obj_add_event_cb(o,event,c,&a);}
void setop(RioIsland&i,lv_obj_t*o,Op op){for(unsigned n=0;n<i.nclick;n++)if(i.click[n].obj==o)i.click[n].op=op;}
void cta(RioIsland&i,int n,int x,int y,int w,int h,const char* name,Op op,uint32_t col,uint32_t tc){
 pos(i.cta[n],x,y,w,h);bg(i.cta[n],col);
 const char* icon=op==Op::Approve?LV_SYMBOL_OK:op==Op::Reject?LV_SYMBOL_CLOSE:op==Op::Retry?LV_SYMBOL_REFRESH:op==Op::Stop?LV_SYMBOL_STOP:op==Op::Open?LV_SYMBOL_RIGHT:"";
 visible(i.ctaGlyph[n],*icon);text(i.ctaGlyph[n],icon);fg(i.ctaGlyph[n],tc);
 lv_text_attributes_t attr{};int width=lv_text_get_width(name,strlen(name),&rio_google_sans_bold_16,&attr);int start=(w-width-(*icon?22:0))/2;
 pos(i.ctaGlyph[n],start,14,20,24);pos(i.ctaText[n],start+(*icon?22:0),14,width+5,24);text(i.ctaText[n],name);fg(i.ctaText[n],tc);
 setop(i,i.cta[n],op);visible(i.cta[n],op!=Op::None);
}
void layout(RioIsland&i){
 auto*t=focused(i);i.shown=i.hasApproval||t||i.taskPage;visible(i.root,i.shown);if(!i.shown)return;
 const bool listing=i.taskPage&&!i.taskDetail;
 visible(i.listTitle,listing);visible(i.listHint,listing);visible(i.listPrev,false);visible(i.listNext,false);visible(i.listEmpty,false);for(auto&r:i.rows){visible(r.box,false);r.id=0;}
 if(listing){
  for(auto*o:{i.pill,i.small,i.scrim,i.card,i.fold})visible(o,false);
  unsigned order[RIO_MAX_TASKS]{},count=0;
  auto priority=[](const RioTask&t){switch(t.state){case RIO_TASK_RUNNING:return 5;case RIO_TASK_PAUSED:return 4;case RIO_TASK_WAITING:return 3;case RIO_TASK_DONE:return 2;case RIO_TASK_FAILED:return 1;default:return 0;}};
  for(unsigned n=0;n<i.count;n++){if(i.listApproval&&i.tasks[n].id==i.approval.task_id)continue;unsigned j=count++;while(j&&priority(i.tasks[order[j-1]])<priority(i.tasks[n])){order[j]=order[j-1];--j;}order[j]=n;}
  unsigned total=count+unsigned(i.listApproval),focusIndex=0;for(unsigned n=0;n<count;n++)if(i.tasks[order[n]].id==i.focus)focusIndex=n+unsigned(i.listApproval);
  i.listTotal=total;
 unsigned start=i.listFollow?(focusIndex/4)*4:i.listStart;i.listFollow=false;if(start>=total)start=total?((total-1)/4)*4:0;i.listStart=start;
  // Approval is a real request, not a synthetic task. Its exact scope remains in the detail view.
  for(unsigned n=0;n<4&&start+n<total;n++){auto&r=i.rows[n];unsigned k=start+n;bool ap=i.listApproval&&k==0;auto*q=ap?find(i,i.approval.task_id):&i.tasks[order[k-unsigned(i.listApproval)]];r.id=ap?i.approval.id:q->id;r.approval=ap;visible(r.box,true);pos(r.box,n==3?78:58,84+82*n,n==3?310:350,n==3?64:74);pos(r.status,n==3?216:256,n==3?22:27,75,26);pos(r.icon,15,n==3?12:16,40,40);pos(r.title,68,n==3?13:20,170,22);pos(r.sub,68,n==3?35:40,172,19);pos(r.track,68,n==3?55:62,n==3?208:248,4);
   uint32_t c=ap?amber:accent(q);bool chosen=focusIndex==k,progress=q&&q->state==RIO_TASK_RUNNING&&!ap;
   bg(r.box,chosen?0x20242A:0x191A1E);outline(r.box,ap?0x554638:chosen?0x42556A:0x292B31);bg(r.icon,ap||!progress?c:0x192029);text(r.glyph,ap?LV_SYMBOL_RIGHT:glyph(q));fg(r.glyph,progress?c:0x142027);
   visible(r.ring,progress);if(progress)ring(r.ring,q->progress<0?0:q->progress,c);
   text(r.title,q?q->title:i.approval.action);char detail[104],val[32];if(ap){snprintf(detail,sizeof detail,"%s · %us",i.approval.action,unsigned(i.approval.expires_in_ms/1000));snprintf(val,sizeof val,"Review");}
   else{snprintf(detail,sizeof detail,"%s",q->outcome_unconfirmed?"Outcome unconfirmed":q->subtitle[0]?q->subtitle:kind(q->kind));if(q->state==RIO_TASK_RUNNING&&q->progress>=0)snprintf(val,sizeof val,"%d%%",q->progress);else snprintf(val,sizeof val,"%s",q->outcome_unconfirmed?"Check":q->state==RIO_TASK_DONE?"Open":q->state==RIO_TASK_FAILED?"Retry":q->state==RIO_TASK_WAITING?"Next":q->state==RIO_TASK_PAUSED?"Paused":q->state==RIO_TASK_CANCELLED?"Closed":"Live");}
   text(r.sub,detail);text(r.status,val);fg(r.status,c);visible(r.track,progress&&q->progress>=0);if(progress&&q->progress>=0){lv_obj_set_width(r.fill,(n==3?208:248)*q->progress/100);bg(r.fill,c);}
  }
  char hint[64];if(total>4)snprintf(hint,sizeof hint,"%u–%u / %u",start+1,std::min(start+4,total),total);else snprintf(hint,sizeof hint,"%s",total?"Tap to open":"");
  text(i.listHint,hint);visible(i.listPrev,start>=4);visible(i.listNext,start+4<total);visible(i.listEmpty,total==0);
  return;
 }
 const bool ap=i.hasApproval,done=t&&t->state==RIO_TASK_DONE,fail=t&&(t->state==RIO_TASK_FAILED||t->state==RIO_TASK_CANCELLED),unknown=t&&t->outcome_unconfirmed,queued=t&&t->state==RIO_TASK_WAITING;
 uint32_t ac=ap?amber:accent(t);char buff[120]{};const char* title=ap?i.approval.action:t?t->title:"No tasks";
 if(ap&&(!strcmp(title,"run_build")||!strcmp(title,"build.run")||!strcmp(title,"run build")))title="Run build?";
 bool two=!ap&&other(i)&&!i.taskPage;
 visible(i.pill,!i.expanded);visible(i.small,!i.expanded&&two);visible(i.scrim,i.expanded);visible(i.card,i.expanded);visible(i.fold,i.expanded);
 pos(i.pill,two?121:115,52,two?196:236,46);rio_glass::panel(i.pill,0x24262B,(ap||fail)?ac:0x4A4E57,true);pos(i.pillTitle,49,13,two?98:135,21);text(i.pillTitle,title);pos(i.pillValue,two?143:182,13,48,21);
 if(ap)snprintf(buff,sizeof buff,"%us",unsigned(i.approval.expires_in_ms/1000));else if(done)snprintf(buff,sizeof buff,"%u files",unsigned(t->files+t->shots));else if(unknown)snprintf(buff,sizeof buff,"Check");else if(fail)snprintf(buff,sizeof buff,"Retry");else if(queued)snprintf(buff,sizeof buff,"Next");else if(t&&t->progress>=0)snprintf(buff,sizeof buff,"%d%%",t->progress);else if(t)snprintf(buff,sizeof buff,"Live");else buff[0]=0;
 text(i.pillValue,buff);fg(i.pillValue,ac);const bool progress=t&&t->state==RIO_TASK_RUNNING&&!ap;visible(i.pillRing,progress);visible(i.pillGlyph,!progress);ring(i.pillRing,t?t->progress:0,ac);if(!progress){bg(i.pillGlyph,ac);auto*l=lv_obj_get_child(i.pillGlyph,0);text(l,ap?LV_SYMBOL_RIGHT:glyph(t));}
 if(two){auto*n=other(i);ring(i.smallRing,n->progress<0?0:n->progress,accent(n));text(i.smallGlyph,glyph(n));}
 if(!i.expanded)return;
 int height=ap?310:done?272:fail?256:260;pos(i.card,63,56,340,height);
 rio_glass::panel(i.card,(ap||unknown)?0x302820:fail?0x302329:0x262D2B,(ap||unknown)?0x77634A:fail?0x725052:0x5C746D);

 bg(i.cardIcon,ap||done||fail?ac:0x26352F);visible(i.cardRing,progress);ring(i.cardRing,t?t->progress:0,ac);text(i.cardGlyph,ap?LV_SYMBOL_RIGHT:glyph(t));fg(i.cardGlyph,ap||done||fail?0x10231A:ac);
 pos(i.heading,84,42,(ap||progress)?174:231,27);if(done){snprintf(buff,sizeof buff,"%.54s ready",title);text(i.heading,buff);}else text(i.heading,title);pos(i.subtitle,84,68,238,24);
 if(ap)snprintf(buff,sizeof buff,"Step %u · review exact scope",unsigned(i.approval.agent_step?i.approval.agent_step:1));else if(done)snprintf(buff,sizeof buff,"%u deliverables ready",unsigned(t->files+t->shots));else if(unknown)snprintf(buff,sizeof buff,"Outcome unconfirmed");else if(fail)snprintf(buff,sizeof buff,"%s · %s",kind(t->kind),t->state==RIO_TASK_FAILED?"Failed":"Cancelled");else if(t)snprintf(buff,sizeof buff,"%s · %s",kind(t->kind),queued?"Queued":t->state==RIO_TASK_PAUSED?"Paused":"Working");else snprintf(buff,sizeof buff,"Everything is quiet");
 text(i.subtitle,buff);visible(i.value,ap||progress);if(ap)snprintf(buff,sizeof buff,"%us",unsigned(i.approval.expires_in_ms/1000));else if(t&&t->progress>=0)snprintf(buff,sizeof buff,"%d%%",t->progress);else snprintf(buff,sizeof buff,"Live");text(i.value,buff);fg(i.value,ap?amber:ink);
 for(int n=0;n<6;n++){visible(i.slot[n],!done&&!ap&&!unknown&&t);int measured=t?t->progress:-1;int filled=measured<0?0:measured*6/100;bg(i.slot[n],fail?(n==std::max(0,std::min(5,filled))?red:0x3B3D44):n<filled?ac:n==filled&&progress?ink:0x2D2E34);lv_obj_set_style_shadow_width(i.slot[n],n==filled&&progress?8:0,0);lv_obj_set_style_shadow_color(i.slot[n],co(ink),0);lv_obj_set_style_shadow_opa(i.slot[n],LV_OPA_60,0);}
 visible(i.message,!done&&t&&!ap||ap);const int messageWidth=(ap||unknown)?292:std::min(292,std::max(112,int(strlen(t?t->subtitle:""))*8+32));pos(i.message,24,ap?106:i.taskPage?128:134,messageWidth,ap?40:30);pos(i.messageText,12,ap?10:5,messageWidth-24,24);text(i.messageText,ap?i.approval.scope:unknown?"Check locally before retry":t?t->subtitle:"");fg(i.messageText,unknown?amber:fail?red:muted);
 visible(i.approvalBar,ap);if(ap){lv_obj_set_width(i.approvalFill,i.approval.agent_step>=2?292:144);}
 visible(i.fileFan,done);if(done){
  RioAttachment actual[2]{};unsigned count=rio_app_copy_task_attachments(t->id,actual,2);
  for(int k=0;k<2;k++){visible(i.fileCards[k],unsigned(k)<t->files+t->shots);char n[72];if(unsigned(k)<count){snprintf(n,sizeof n,"%s",actual[k].name);text(i.fileGlyph[k],actual[k].is_image?LV_SYMBOL_IMAGE:LV_SYMBOL_FILE);}else{snprintf(n,sizeof n,"%s %d",t->files?"File":"Image",k+1);text(i.fileGlyph[k],t->files?LV_SYMBOL_FILE:LV_SYMBOL_IMAGE);}text(i.fileText[k],n);}
 }
 for(int n=0;n<2;n++){unsigned cnt=t?(n?t->files:t->shots):0;visible(i.chips[n],!ap&&cnt&&i.taskPage&&!done);snprintf(buff,sizeof buff,"%s %u",n?"Files":"Shots",cnt);text(i.chipText[n],buff);}
 if(ap){cta(i,0,24,180,292,50,"Approve…",Op::Approve,amber,0x30200C);cta(i,1,24,238,292,46,"Reject",Op::Reject,0x3D2020,red);}
 else if(done){cta(i,0,24,200,142,46,"Dismiss",Op::Dismiss,surface,ink);cta(i,1,174,200,142,46,"Open",Op::Open,mint,0x10231A);}
 else if(unknown){cta(i,0,24,182,292,46,"Close",Op::Fold,surface,ink);cta(i,1,0,0,0,0,"",Op::None,surface,ink);}
 else if(fail){cta(i,0,24,182,142,46,t&&t->files?"Log":"Details",Op::Open,surface,ink);cta(i,1,174,182,142,46,"Retry…",Op::Retry,red,0x3C1616);}
 else if(t){bool stop=t->can_stop&&!t->pending,resume=t->state==RIO_TASK_PAUSED&&t->can_resume&&!t->pending;cta(i,0,24,186,142,46,i.taskPage?(t->files?"Files":t->shots?"Shots":"Close"):"Open",i.taskPage?(t->files||t->shots?Op::Open:Op::Fold):Op::Open,surface,ink);cta(i,1,174,186,142,46,resume?"Continue":t->pending?"Pending":stop?"Stop":"Close",resume||stop?Op::Stop:Op::Fold,resume?0x244338:stop?0x3D2020:surface,resume?mint:stop?red:ink);}
 else{cta(i,0,24,186,292,46,"Close",Op::Fold,surface,ink);cta(i,1,0,0,0,0,"",Op::None,surface,ink);}
 pos(i.fold,104,56+height+14,258,21);text(i.fold,"Swipe up to fold");
 if(i.press.op!=Op::None&&!same(i.press,intent(i,i.press.op)))i.press={};
}
void tick(lv_timer_t* timer){auto&i=*(RioIsland*)lv_timer_get_user_data(timer);const auto*t=focused(i);if(!i.shown||i.hasApproval||!t||t->state!=RIO_TASK_RUNNING)return;if(t->progress<0){int step=int((lv_tick_get()/160)%6);ring(i.pillRing,20+step*10,accent(t));if(i.expanded)for(int k=0;k<6;k++)bg(i.slot[k],k==step?ink:0x2D2E34);}}
}
RioIsland* rio_island_create(lv_obj_t* parent,RioCallbacks cb,void(*notify)(void*),void*ctx){
 auto*i=new(std::nothrow) RioIsland;if(!i)return nullptr;i->cb=cb;i->changed=notify;i->ctx=ctx;
 i->root=box(parent,0,0,466,466,0,0,LV_OPA_TRANSP);
 i->pill=box(i->root,115,52,236,46,23,0x121316);rio_glass::install(i->pill,true);bind(*i,i->pill,Op::Toggle);
 i->pillRing=arc(i->pill,10,10,28,4);i->pillGlyph=box(i->pill,10,10,26,26,13,mint);label(i->pillGlyph,0,6,26,19,&lv_font_montserrat_14,0x10231A,LV_SYMBOL_OK,LV_TEXT_ALIGN_CENTER);
 i->pillTitle=label(i->pill,49,13,135,21,&rio_google_sans_bold_16,ink,"");i->pillValue=label(i->pill,182,13,48,21,&rio_google_sans_bold_16,mint,"",LV_TEXT_ALIGN_RIGHT);
 i->small=box(i->root,323,52,46,46,23,0x121316);outline(i->small,0x282A30);bind(*i,i->small,Op::Next);i->smallRing=arc(i->small,9,9,28,4);i->smallGlyph=label(i->small,10,13,26,23,&lv_font_montserrat_14,blue,LV_SYMBOL_SETTINGS,LV_TEXT_ALIGN_CENTER);
 i->scrim=box(i->root,0,47,466,419,0,0,LV_OPA_30);bind(*i,i->scrim,Op::Fold);
 i->card=box(i->root,63,56,340,260,44,0x15201B);rio_glass::install(i->card);bind(*i,i->card,Op::Toggle);
 i->cardIcon=box(i->card,24,42,48,48,24,0x26352F);i->cardGlyph=label(i->cardIcon,0,13,48,26,&lv_font_montserrat_20,mint,LV_SYMBOL_RIGHT,LV_TEXT_ALIGN_CENTER);i->cardRing=arc(i->card,26,44,44,4);
 i->heading=label(i->card,84,42,196,27,&rio_google_sans_18,ink,"");i->subtitle=label(i->card,84,68,238,23,&rio_google_sans_14,muted,"");i->value=label(i->card,255,42,65,43,&rio_google_sans_bold_26,ink,"",LV_TEXT_ALIGN_RIGHT);
 for(int n=0;n<6;n++)i->slot[n]=box(i->card,24+50*n,112,45,6,3,0x303239);
 i->message=box(i->card,24,134,292,40,14,0x202126);i->messageText=label(i->message,12,10,268,22,&rio_google_sans_14,muted,"");i->approvalBar=box(i->card,24,158,292,6,3,0x303239);i->approvalFill=box(i->approvalBar,0,0,144,6,3,amber);lv_obj_set_style_shadow_width(i->approvalFill,8,0);lv_obj_set_style_shadow_color(i->approvalFill,co(amber),0);lv_obj_set_style_shadow_opa(i->approvalFill,LV_OPA_30,0);
 i->fileFan=box(i->card,88,100,164,94,0,0,LV_OPA_TRANSP);
 for(int n=0;n<2;n++){i->fileCards[n]=box(i->fileFan,8+n*69,7-n*4,76,80,10,n?0xDAE2ED:0xD1E6D8);lv_obj_set_style_transform_rotation(i->fileCards[n],n?65:-75,0);i->fileGlyph[n]=label(i->fileCards[n],0,8,76,35,&lv_font_montserrat_24,0x244D6F,LV_SYMBOL_FILE,LV_TEXT_ALIGN_CENTER);i->fileText[n]=label(i->fileCards[n],3,52,70,21,&rio_google_sans_14,0x10231A,"",LV_TEXT_ALIGN_CENTER);}
 for(int n=0;n<2;n++){i->chips[n]=box(i->card,24+150*n,158,140,25,13,0x252A2E);i->chipText[n]=label(i->chips[n],0,4,140,20,&rio_google_sans_14,ink,"",LV_TEXT_ALIGN_CENTER);bind(*i,i->chips[n],n?Op::Files:Op::Shots);}
 for(int n=0;n<2;n++){i->cta[n]=box(i->card,24+n*150,186,142,46,24,surface);i->ctaText[n]=label(i->cta[n],0,14,142,24,&rio_google_sans_bold_16,ink,"",LV_TEXT_ALIGN_LEFT);i->ctaGlyph[n]=label(i->cta[n],0,14,20,24,&lv_font_montserrat_16,ink,"",LV_TEXT_ALIGN_CENTER);bind(*i,i->cta[n],Op::None);}
 i->fold=label(i->root,104,332,258,21,&rio_google_sans_14,muted,"Swipe up to fold",LV_TEXT_ALIGN_CENTER);bind(*i,i->fold,Op::Fold);
 i->listTitle=label(i->root,70,52,326,30,&rio_google_sans_20,ink,"Tasks",LV_TEXT_ALIGN_CENTER);i->listHint=label(i->root,153,408,160,22,&rio_google_sans_14,muted,"",LV_TEXT_ALIGN_CENTER);
 i->listPrev=box(i->root,115,397,36,36,18,surface);label(i->listPrev,0,8,36,22,&rio_google_sans_bold_16,ink,"‹",LV_TEXT_ALIGN_CENTER);bind(*i,i->listPrev,Op::PagePrev);
 i->listNext=box(i->root,315,397,36,36,18,surface);label(i->listNext,0,8,36,22,&rio_google_sans_bold_16,ink,"›",LV_TEXT_ALIGN_CENTER);bind(*i,i->listNext,Op::PageNext);
 i->listEmpty=box(i->root,89,158,288,145,35,0x15171B);label(i->listEmpty,0,23,288,46,&lv_font_montserrat_24,mint,LV_SYMBOL_LIST,LV_TEXT_ALIGN_CENTER);label(i->listEmpty,0,67,288,28,&rio_google_sans_20,ink,"No tasks yet",LV_TEXT_ALIGN_CENTER);label(i->listEmpty,12,101,264,22,&rio_google_sans_14,muted,"Start by talking to RIO",LV_TEXT_ALIGN_CENTER);
 for(unsigned n=0;n<4;n++){auto&r=i->rows[n];r.box=box(i->root,58,84+82*n,350,74,37,0x17191C);bind(*i,r.box,Op::Row,n);r.icon=box(r.box,15,16,40,40,20,mint);r.glyph=label(r.icon,0,9,40,24,&lv_font_montserrat_16,0x142027,"",LV_TEXT_ALIGN_CENTER);r.ring=arc(r.box,13,14,38,3);r.title=label(r.box,68,20,186,22,&rio_google_sans_bold_16,ink,"");r.sub=label(r.box,68,40,182,19,&rio_google_sans_14,muted,"");r.status=label(r.box,256,27,75,26,&rio_google_sans_bold_16,mint,"",LV_TEXT_ALIGN_RIGHT);r.track=box(r.box,68,62,248,4,2,0x303239);r.fill=box(r.track,0,0,1,3,2,mint);}
 i->timer=lv_timer_create(tick,160,i);visible(i->root,false);return i;
}
RioIslandState rio_island_refresh(RioIsland*i,const RioModel*m){if(!i||!m)return {};
 bool taskPage=m->page==RIO_TASKS;bool reset=!i->initialized||i->taskPage!=taskPage||i->epoch!=m->service_epoch;
 if(reset){i->dismissed=0;i->focus=0;i->listStart=0;i->expanded=taskPage&&m->task_detail_open;i->press={};}
 i->initialized=true;i->taskPage=taskPage;i->epoch=m->service_epoch;i->count=0;i->active=0;i->failed=0;
 for(unsigned n=0;n<m->task_count&&n<RIO_MAX_TASKS;n++){const auto&t=m->tasks[n];if(!t.id||!t.title[0])continue;i->tasks[i->count++]=t;if(live(t.state))i->active++;if(t.state==RIO_TASK_FAILED&&!t.outcome_unconfirmed)i->failed++;}
 i->taskDetail=m->task_detail_open;i->listApproval=m->approval_valid&&m->approval.id&&m->approval.expires_in_ms;i->hasApproval=i->listApproval&&(!taskPage||!i->taskDetail||m->selected_task==m->approval.task_id);if(taskPage)i->expanded=i->taskDetail;i->approval=m->approval;i->approvalPending=m->approval_decision_pending;
 if(m->selected_task!=i->lastSelected&&find(*i,m->selected_task)){i->focus=m->selected_task;i->listFollow=true;if(taskPage&&m->task_detail_open)i->expanded=true;}
 i->lastSelected=m->selected_task;if(!find(*i,i->focus)||i->focus==i->dismissed)i->focus=default_focus(*i);
 if(i->press.op!=Op::None&&i->press.op!=Op::Row&&!same(i->press,intent(*i,i->press.op)))i->press={};
 layout(*i);
 bool suspend=!taskPage&&!i->hasApproval&&(m->state==RIO_LISTENING||m->state==RIO_SPEAKING||m->state==RIO_PLAYING||m->state==RIO_OFFLINE||m->conversation_active||m->speech_active);
 if(suspend){visible(i->root,false);return {};}
 return {i->shown,i->expanded,i->active!=0,i->hasApproval,i->active,i->failed};
}
void rio_island_toggle(RioIsland*i){if(i){if(i->taskPage){send(*i,RIO_ACT_SELECT_TASK,i->taskDetail?0:i->focus);return;}i->expanded=!i->expanded;changed(*i);}}
void rio_island_destroy(RioIsland*i){if(i){if(i->timer)lv_timer_delete(i->timer);delete i;}}

void rio_island_hide(RioIsland*i){if(i){visible(i->root,false);i->press={};}}
