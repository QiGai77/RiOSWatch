#include "rio_ui_i18n.h"
#include "rio_app.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
#include "rio_theme.h"
#include "rio_glass.h"
#include "rio_chat_text.h"
#include "rio_pinyin_dict.h"
#include "rio_font_cjk.h"
#include <cstdio>
#include <cstring>
#include <new>
#include <algorithm>

namespace {
lv_font_t font14,font16,font18,font20;
bool fonts_ready=false;
void init_fonts(){
 if(fonts_ready)return;fonts_ready=true;
 static lv_font_t symbols14=lv_font_montserrat_14;symbols14.fallback=&rio_font_cjk;
 font14=rio_google_sans_14;font14.fallback=&symbols14;
 static lv_font_t symbols16=lv_font_montserrat_16;symbols16.fallback=&rio_font_cjk;
 font16=rio_google_sans_16;font16.fallback=&symbols16;
 static lv_font_t symbols18=lv_font_montserrat_18;symbols18.fallback=&rio_font_cjk;
 font18=rio_google_sans_18;font18.fallback=&symbols18;
 static lv_font_t symbols20=lv_font_montserrat_20;symbols20.fallback=&rio_font_cjk;
 font20=rio_google_sans_20;font20.fallback=&symbols20;
}
lv_color_t col(uint32_t c){return rio_theme::color(c);}
struct ChatView {
 lv_obj_t *root{},*scroll{},*bar{},*input{},*plus{},*mic{},*send{},*send_label{},*status{},*avatar_status{},*keyboard{},*prompts{},*busy_dot{},*clock{};
 RioCallbacks cb{};bool brief_enabled=false,keyboard_open=false,prompts_open=false,chat_pressed=false,updating_input=false;
 uint32_t signature=0,session_revision=0;
 lv_obj_t *ime_row{},*lang{},*lang_label{},*pinyin_label{},*prev{},*next{},*candidate[4]{},*candidate_label[4]{};
 lv_obj_t *panel{},*field[3]{},*choice[3]{},*note{},*editor{},*pending{},*details{},*chevron{};
 bool style=false,saving=false,expanded=false;
 unsigned options[3]{};
 bool chinese=false;char pinyin[7]{};unsigned candidate_page=0;
};
// Lower rows taper into the circle rather than clipping the keyboard's
// back/space/confirm controls outside the physical display.
static const char* const lower_map[]={"1#","q","w","e","r","t","y","u","i","o","p",LV_SYMBOL_BACKSPACE,"\n",
 "pad","ABC","a","s","d","f","g","h","j","k","l","pad","\n",
 "pad","z","x","c","v","b","n","m",",",".","pad","\n",
 "pad",LV_SYMBOL_KEYBOARD,LV_SYMBOL_LEFT," ",LV_SYMBOL_RIGHT,LV_SYMBOL_OK,"pad",""};
static const char* const upper_map[]={"1#","Q","W","E","R","T","Y","U","I","O","P",LV_SYMBOL_BACKSPACE,"\n",
 "pad","abc","A","S","D","F","G","H","J","K","L","pad","\n",
 "pad","Z","X","C","V","B","N","M",",",".","pad","\n",
 "pad",LV_SYMBOL_KEYBOARD,LV_SYMBOL_LEFT," ",LV_SYMBOL_RIGHT,LV_SYMBOL_OK,"pad",""};
static const char* const special_map[]={"abc","1","2","3","4","5","6","7","8","9","0",LV_SYMBOL_BACKSPACE,"\n",
 "pad","+","-","_","/","*","=","%","!","?","#","pad","\n",
 "pad","(",")","[","]","@",":",";",",",".","pad","\n",
 "pad",LV_SYMBOL_KEYBOARD,LV_SYMBOL_LEFT," ",LV_SYMBOL_RIGHT,LV_SYMBOL_OK,"pad",""};
constexpr lv_buttonmatrix_ctrl_t hide=LV_BUTTONMATRIX_CTRL_HIDDEN;
constexpr lv_buttonmatrix_ctrl_t no_repeat=LV_BUTTONMATRIX_CTRL_NO_REPEAT;
constexpr lv_buttonmatrix_ctrl_t key(unsigned v){return static_cast<lv_buttonmatrix_ctrl_t>(v);}
static const lv_buttonmatrix_ctrl_t key_ctrl[]={
 key(5|no_repeat),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(7),
 key(2|hide),key(5|no_repeat),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(4),key(2|hide),
 key(4|hide),key(3),key(3),key(3),key(3),key(3),key(3),key(3),key(3),key(3),key(4|hide),
 key(10|hide),key(4|no_repeat),key(3),key(10),key(3),key(4|no_repeat),key(10|hide)};
lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,uint32_t bg,int radius){
 auto* o=lv_obj_create(p);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
 if(bg){lv_obj_set_style_bg_color(o,col(bg),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);}else lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,0);
 lv_obj_set_style_radius(o,radius,0);lv_obj_remove_flag(o,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));return o;
}
lv_obj_t* text(lv_obj_t* p,const char* s,int x,int y,int w,const lv_font_t* f,uint32_t c,lv_text_align_t align=LV_TEXT_ALIGN_LEFT){
 auto* l=lv_label_create(p);lv_label_set_text(l,s);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_pos(l,x,y);lv_obj_set_width(l,w);
 lv_obj_set_style_text_font(l,f,0);lv_obj_set_style_text_color(l,col(c),0);lv_obj_set_style_text_align(l,align,0);return l;
}
void show(lv_obj_t* o,bool on){if(!o)return;if(on)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
void send(ChatView* h,RioAction a,uint32_t v=0){if(h->cb.dispatch)h->cb.dispatch(a,v,h->cb.ctx);}
void draft(ChatView* h,const char* s){if(h->cb.chat_draft)h->cb.chat_draft(s,h->cb.ctx);}
const char* pinyin_candidates(const char* key){
 unsigned lo=0,hi=sizeof rio_pinyin::dict/sizeof rio_pinyin::dict[0];
 while(lo<hi){unsigned mid=lo+(hi-lo)/2;int c=std::strcmp(key,rio_pinyin::dict[mid].key);
  if(!c)return rio_pinyin::dict[mid].candidates;if(c<0)hi=mid;else lo=mid+1;}
 return "";
}
void ime_refresh(ChatView* h){
 show(h->ime_row,h->keyboard_open);lv_label_set_text(h->lang_label,h->chinese?"中":"EN");
 const char* candidates=h->chinese?pinyin_candidates(h->pinyin):"";
 unsigned total=unsigned(std::strlen(candidates)/3); // font subset contains only BMP CJK
 if(h->candidate_page*4>=total)h->candidate_page=0;
 lv_label_set_text(h->pinyin_label,h->chinese?(h->pinyin[0]?h->pinyin:"拼音"):"English");
 for(unsigned i=0;i<4;++i){unsigned at=h->candidate_page*4+i;
  bool valid=at<total;show(h->candidate[i],valid);
  if(valid){char c[4]{};std::memcpy(c,candidates+at*3,3);lv_label_set_text(h->candidate_label[i],c);}
 }
 show(h->prev,h->chinese&&h->candidate_page>0);show(h->next,h->chinese&&(h->candidate_page+1)*4<total);
}
void ime_clear(ChatView* h){h->pinyin[0]=0;h->candidate_page=0;ime_refresh(h);}
bool ime_commit(ChatView* h,unsigned index=0,bool raw=false){
 if(!h->pinyin[0])return true;
 const char* chars=pinyin_candidates(h->pinyin);unsigned size=unsigned(std::strlen(chars)/3);
 char value[7]{};unsigned at=h->candidate_page*4+index;
 if(!raw&&at<size)std::memcpy(value,chars+at*3,3);
 else if(raw||!size)std::memcpy(value,h->pinyin,sizeof h->pinyin);
 else return false;
 if(std::strlen(lv_textarea_get_text(h->input))+std::strlen(value)>512){
  lv_label_set_text(h->pinyin_label,"512B max");return false;
 }
 lv_textarea_add_text(h->input,value);ime_clear(h);return true;
}
void keyboard_set(ChatView* h,bool open){
 if(h->keyboard_open==open)return;h->keyboard_open=open;show(h->keyboard,open);ime_refresh(h);
 if(open){
  show(h->prompts,false);h->prompts_open=false;
  lv_obj_set_pos(h->bar,66,208);lv_obj_set_size(h->bar,334,54);
  lv_obj_set_pos(h->scroll,62,110);lv_obj_set_size(h->scroll,342,92);
 }else{
  lv_obj_set_pos(h->bar,66,349);lv_obj_set_size(h->bar,334,58);
  lv_obj_set_pos(h->scroll,62,110);lv_obj_set_size(h->scroll,342,230);
 }
 lv_obj_scroll_to_y(h->scroll,100000,LV_ANIM_OFF);
}
void input_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));auto* ta=static_cast<lv_obj_t*>(lv_event_get_target(e));auto code=lv_event_get_code(e);
 if(code==LV_EVENT_VALUE_CHANGED){if(!h->updating_input){const char* s=lv_textarea_get_text(ta);draft(h,s);}}
 else if(code==LV_EVENT_FOCUSED){keyboard_set(h,true);}
 else if(code==LV_EVENT_READY||code==LV_EVENT_CANCEL){keyboard_set(h,false);lv_obj_clear_state(ta,LV_STATE_FOCUSED);}
}
void keyboard_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));auto code=lv_event_get_code(e);
 if(code==LV_EVENT_READY||code==LV_EVENT_CANCEL){keyboard_set(h,false);return;}
 if(code!=LV_EVENT_VALUE_CHANGED)return;
 if(!h->chinese){lv_keyboard_def_event_cb(e);return;}
 const auto button=lv_keyboard_get_selected_button(h->keyboard);
 if(button==LV_BUTTONMATRIX_BUTTON_NONE)return;
 const char* key=lv_keyboard_get_button_text(h->keyboard,button);if(!key)return;
 if(!std::strcmp(key,"ABC")||!std::strcmp(key,"abc")||!std::strcmp(key,"1#")){
  if(!ime_commit(h))return;
  lv_keyboard_set_mode(h->keyboard,!std::strcmp(key,"ABC")?LV_KEYBOARD_MODE_TEXT_UPPER:!std::strcmp(key,"abc")?LV_KEYBOARD_MODE_TEXT_LOWER:LV_KEYBOARD_MODE_SPECIAL);
 }else if(!std::strcmp(key,LV_SYMBOL_CLOSE)||!std::strcmp(key,LV_SYMBOL_KEYBOARD)||!std::strcmp(key,LV_SYMBOL_OK)||!std::strcmp(key,LV_SYMBOL_NEW_LINE)){
  if(ime_commit(h))keyboard_set(h,false);
 }else if(!std::strcmp(key,LV_SYMBOL_BACKSPACE)){
  const size_t n=std::strlen(h->pinyin);if(n){h->pinyin[n-1]=0;h->candidate_page=0;ime_refresh(h);}else lv_textarea_delete_char(h->input);
 }else if(!std::strcmp(key,LV_SYMBOL_LEFT)||!std::strcmp(key,LV_SYMBOL_RIGHT)){
  if(ime_commit(h)){if(!std::strcmp(key,LV_SYMBOL_LEFT))lv_textarea_cursor_left(h->input);else lv_textarea_cursor_right(h->input);}
 }else if(key[0]&&key[1]==0&&((key[0]>='a'&&key[0]<='z')||(key[0]>='A'&&key[0]<='Z'))){
  const size_t n=std::strlen(h->pinyin);if(n==sizeof h->pinyin-1){lv_label_set_text(h->pinyin_label,"Choose");return;}
  h->pinyin[n]=char(key[0]>='A'&&key[0]<='Z'?key[0]-'A'+'a':key[0]);h->pinyin[n+1]=0;h->candidate_page=0;ime_refresh(h);
 }else if(!std::strcmp(key," ")&&h->pinyin[0]){ime_commit(h);}
 else if(ime_commit(h))lv_textarea_add_text(h->input,key);
}
void language_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(h->chinese&&!ime_commit(h,0,true))return;
 h->chinese=!h->chinese;ime_refresh(h);
}
void candidate_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));auto* target=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
 if(target==h->prev){if(h->candidate_page)--h->candidate_page;ime_refresh(h);}
 else if(target==h->next){++h->candidate_page;ime_refresh(h);}
 else for(unsigned i=0;i<4;++i)if(target==h->candidate[i]){ime_commit(h,i);break;}
}
void back_event(lv_event_t* e){send(static_cast<ChatView*>(lv_event_get_user_data(e)),RIO_ACT_BACK);}
void plus_event(lv_event_t* e){auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));h->prompts_open=!h->prompts_open;show(h->prompts,h->prompts_open);}
struct Prompt {ChatView* h;const char* text;};
Prompt prompts[3]{};
void prompt_click(lv_event_t* e){
 auto* p=static_cast<Prompt*>(lv_event_get_user_data(e));if(!p||!p->h)return;
 ime_clear(p->h);p->h->updating_input=true;lv_textarea_set_text(p->h->input,p->text);p->h->updating_input=false;draft(p->h,p->text);show(p->h->prompts,false);p->h->prompts_open=false;
 lv_textarea_set_cursor_pos(p->h->input,LV_TEXTAREA_CURSOR_LAST);
}
void send_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 // Busy state is mirrored on the send button: 0 sends, 1 stops.
 if(lv_obj_has_state(h->send,LV_STATE_USER_1))send(h,RIO_ACT_STOP,0);
 else if(ime_commit(h)){draft(h,lv_textarea_get_text(h->input));send(h,RIO_ACT_CHAT_SEND,0);}
}
void mic_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));auto code=lv_event_get_code(e);
 if(code==LV_EVENT_PRESSED&&!h->chat_pressed){h->chat_pressed=true;send(h,RIO_ACT_TALK_START);}
 else if((code==LV_EVENT_RELEASED||code==LV_EVENT_PRESS_LOST)&&h->chat_pressed){h->chat_pressed=false;send(h,RIO_ACT_TALK_END);}
}
void tasks_event(lv_event_t* e){send(static_cast<ChatView*>(lv_event_get_user_data(e)),RIO_ACT_TASKS);}
void approval_event(lv_event_t* e){send(static_cast<ChatView*>(lv_event_get_user_data(e)),RIO_ACT_APPROVAL_VIEW);}
#include "rio_chat_panel.h"
void cleanup(lv_event_t* e){delete static_cast<ChatView*>(lv_event_get_user_data(e));}
void add_bubble(ChatView* h,RioChatRole role,const char* body){
 const int pad=14;
 const bool user=role==RIO_CHAT_USER;
 const bool notice=role==RIO_CHAT_NOTICE;
 const char* message=body?body:"";
 auto* probe=lv_label_create(h->scroll);
 lv_obj_set_style_text_font(probe,&font16,0);lv_label_set_text(probe,message);
 lv_obj_update_layout(probe);
 int w=std::clamp<int>(int(lv_obj_get_width(probe))+2*pad,68,288);
 lv_obj_set_width(probe,w-2*pad);lv_label_set_long_mode(probe,LV_LABEL_LONG_WRAP);
 lv_obj_update_layout(probe);int th=lv_obj_get_height(probe),bh=std::max(th+22,38);
 lv_obj_delete(probe);
 uint32_t bg=user?0xA8C7FA:notice?0x2B2520:0x202126;
 uint32_t fg=user?0x102541:notice?0xFFD5A0:0xE7E8EF;
 auto* holder=box(h->scroll,0,0,342,bh,0,0);
 auto* row=box(holder,user?342-w:0,0,w,bh,bg,22);
 lv_obj_set_style_pad_all(row,0,0);
 auto* l=text(row,message,pad,11,w-2*pad,&font16,fg);lv_obj_set_height(l,th);
}
const RioTask* chosen_task(const RioModel* m){
 if(!m->task_count)return nullptr;
 for(uint8_t i=0;i<m->task_count;++i)if(m->tasks[i].state==RIO_TASK_RUNNING||m->tasks[i].state==RIO_TASK_WAITING)return &m->tasks[i];
 return &m->tasks[0];
}
const char* task_status(RioTaskState state){
 switch(state){case RIO_TASK_RUNNING:return "RUNNING";case RIO_TASK_PAUSED:return "PAUSED";case RIO_TASK_WAITING:return "WAITING";case RIO_TASK_DONE:return "COMPLETE";case RIO_TASK_FAILED:return "FAILED";case RIO_TASK_CANCELLED:return "CANCELLED";default:return "TASK";}
}
// Route one-tap actions through the same scoped dispatcher as typed messages.
void brief_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(!h->brief_enabled||h->keyboard_open||h->prompts_open||lv_textarea_get_text(h->input)[0])return;
 h->brief_enabled=false;
 draft(h,"Catch me up");
 send(h,RIO_ACT_CHAT_SEND);
}
void weather_event(lv_event_t* e){
 send(static_cast<ChatView*>(lv_event_get_user_data(e)),RIO_ACT_DETAIL,RIO_APP_WEATHER);
}
void inbox_event(lv_event_t* e){
 send(static_cast<ChatView*>(lv_event_get_user_data(e)),RIO_ACT_DETAIL,RIO_APP_NOTIFICATIONS);
}
void shortcuts(ChatView* h,const RioModel* m){
 auto* row=box(h->scroll,0,0,342,110,0,0);
 auto button=[&](int x,int y,int w,const char* title,uint32_t bg,uint32_t fg,lv_event_cb_t cb){
  auto* b=box(row,x,y,w,50,bg,25);
  lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,h);
  text(b,title,0,14,w,&font18,fg,LV_TEXT_ALIGN_CENTER);
 };
 if(m->online&&!m->demo)
  button(10,0,322,(rio_ui_i18n::enabled()?LV_SYMBOL_LIST "   帮我回顾":LV_SYMBOL_LIST "   Catch me up"),0xB1CCFF,0x102745,brief_event);
 else
  button(10,0,322,(rio_ui_i18n::enabled()?LV_SYMBOL_LIST "   我的任务":LV_SYMBOL_LIST "   My tasks"),0xB1CCFF,0x102745,tasks_event);
 button(10,59,156,(rio_ui_i18n::enabled()?LV_SYMBOL_ENVELOPE "  收件箱":LV_SYMBOL_ENVELOPE "  Inbox"),0x1D2F2B,0xA8E9C8,inbox_event);
 button(176,59,156,(rio_ui_i18n::enabled()?LV_SYMBOL_IMAGE "  天气":LV_SYMBOL_IMAGE "  Weather"),0x29253B,0xD8C9FF,weather_event);
}
void add_card(ChatView* h,const RioModel* m){
 if(m->approval_valid){
  auto* card=box(h->scroll,0,0,342,124,0x2A2825,24);lv_obj_add_flag(card,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(card,approval_event,LV_EVENT_CLICKED,h);
  text(card,"Approval required",18,13,304,&font16,0xF1CF97);
  auto* title=text(card,m->approval.action[0]?m->approval.action:"Review action",18,38,304,&font18,0xFFFFFF);lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);
  auto* sub=text(card,m->approval.scope,18,65,304,&font14,0xC6C6C6);lv_label_set_long_mode(sub,LV_LABEL_LONG_DOT);
 text(card,LV_SYMBOL_FILE "  Review on watch",18,94,260,&font14,0xA8C7FA);
  text(card,LV_SYMBOL_RIGHT,298,92,26,&font18,0xA8C7FA,LV_TEXT_ALIGN_RIGHT);
  return;
 }
 if(const auto* chosen=chosen_task(m)){
  auto* card=box(h->scroll,0,0,342,120,0x252830,24);lv_obj_add_flag(card,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(card,tasks_event,LV_EVENT_CLICKED,h);
  text(card,chosen->outcome_unconfirmed?"UNCONFIRMED":task_status(chosen->state),18,11,190,&font14,chosen->outcome_unconfirmed?0xFFD39C:0xA8C7FA);
  if(chosen->progress>=0&&chosen->progress<=100&&chosen->state==RIO_TASK_RUNNING){
   auto* track=box(card,166,17,102,6,0x444958,3);
   if(chosen->progress)box(track,0,0,102*chosen->progress/100,6,0x94E2BC,3);
   char pct[8];std::snprintf(pct,sizeof pct,"%d%%",chosen->progress);
   text(card,pct,278,10,46,&font14,0x94E2BC,LV_TEXT_ALIGN_RIGHT);
  }
  auto* title=text(card,chosen->title,18,31,304,&font18,0xFFFFFF);lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);
  auto* sub=text(card,chosen->subtitle,18,56,304,&font14,0xB8BBC4);lv_label_set_long_mode(sub,LV_LABEL_LONG_DOT);
  text(card,LV_SYMBOL_FILE "  Open in Tasks",18,86,260,&font14,0xA8C7FA);
  text(card,LV_SYMBOL_RIGHT,298,84,26,&font18,0xA8C7FA,LV_TEXT_ALIGN_RIGHT);
 }
}
uint32_t signature(const RioModel* m){
 uint32_t s=2166136261u;auto value=[&](uint32_t v){s=(s^v)*16777619u;};
 auto string=[&](const char* p){for(const unsigned char* c=reinterpret_cast<const unsigned char*>(p);*c;++c)value(*c);value(0);};
 value(m->online);value(m->chat_draft[0]!=0);value(m->chat_session_revision);value(m->chat_count);value(m->chat_busy);value(m->approval_valid);value(m->demo);
 if(m->approval_valid){value(m->approval.id);value(m->approval.task_id);string(m->approval.action);string(m->approval.scope);}
 else if(const auto* t=chosen_task(m)){value(t->id);value(t->state);value(t->outcome_unconfirmed);value(t->kind);value(uint32_t(t->progress));string(t->title);string(t->subtitle);}
 for(uint8_t i=0;i<m->chat_count;++i){value(m->chat[i].role);string(m->chat[i].text);}
 return s;
}
}

extern "C" lv_obj_t* rio_chat_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks){
 init_fonts();auto* h=new(std::nothrow) ChatView;if(!h)return nullptr;h->cb=callbacks;
 h->root=box(parent,0,0,RIO_W,RIO_H,0x000000,0);lv_obj_set_user_data(h->root,h);lv_obj_add_event_cb(h->root,cleanup,LV_EVENT_DELETE,h);

 h->clock=text(h->root,model?model->time:"--:--",160,20,146,&font20,0xE7E7EE,LV_TEXT_ALIGN_CENTER);
 auto* header=box(h->root,116,52,260,50,0x17181D,25);
 rio_glass::install(header,true);rio_glass::panel(header,0x17181D,0x33343A,true);
 auto* back=box(h->root,74,58,36,36,0x17181D,18);lv_obj_add_flag(back,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(back,back_event,LV_EVENT_CLICKED,h);
 text(back,LV_SYMBOL_LEFT,0,9,36,&font14,0xE8E7ED,LV_TEXT_ALIGN_CENTER);
 auto* avatar_box=box(header,6,5,42,42,0,0);lv_obj_t* av=lv_image_create(avatar_box);lv_image_set_src(av,rio_seed_image_src());lv_image_set_pivot(av,0,0);lv_image_set_scale(av,45);lv_obj_set_pos(av,2,2);lv_obj_remove_flag(av,LV_OBJ_FLAG_CLICKABLE);
 box(avatar_box,17,19,4,6,0x171622,2);box(avatar_box,27,19,4,6,0x171622,2);
 text(header,"RIO",50,5,105,&font16,0xF5F5F7);
 h->status=text(header,"Gateway",50,24,146,&font14,0xA8C7FA);lv_label_set_long_mode(h->status,LV_LABEL_LONG_DOT);
 text(header,LV_SYMBOL_RIGHT,197,16,20,&font14,0x9CA4B6);
 h->avatar_status=box(header,84,10,8,8,0x9FE6B8,4);
 auto* model_button=box(header,48,0,168,50,0,0);
 lv_obj_add_flag(model_button,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(model_button,profile_event,LV_EVENT_CLICKED,h);
 auto* more=box(header,217,0,43,50,0,0);
 lv_obj_add_flag(more,LV_OBJ_FLAG_CLICKABLE);
 for(int i=0;i<3;i++)box(more,10+i*8,22,4,4,0xB9BBC6,2);
 lv_obj_add_event_cb(more,style_event,LV_EVENT_CLICKED,h);
 auto* refresh=box(header,1,0,47,50,0,0);lv_obj_add_flag(refresh,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(refresh,brief_event,LV_EVENT_CLICKED,h);
 h->scroll=box(h->root,62,110,342,230,0,0);lv_obj_add_flag(h->scroll,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_opa(h->scroll,LV_OPA_TRANSP,0);
 lv_obj_set_flex_flow(h->scroll,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(h->scroll,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
 lv_obj_set_style_pad_row(h->scroll,9,0);lv_obj_set_style_pad_all(h->scroll,0,0);lv_obj_set_scrollbar_mode(h->scroll,LV_SCROLLBAR_MODE_OFF);

 h->prompts=box(h->root,48,302,370,40,0x202127,20);show(h->prompts,false);
 static const char* labels[3]={"Summarize","Plan a task","Write code"};
 static const char* values[3]={"Summarize the current task result","Help me plan this task step by step","Write clean, tested code for "};
 for(int i=0;i<3;++i){prompts[i]={h,values[i]};auto* b=box(h->prompts,6+i*120,4,114,32,0x34363F,16);lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_user_data(b,prompts+i);
 auto* l=text(b,labels[i],2,7,110,&font14,0xE8E7ED,LV_TEXT_ALIGN_CENTER);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_add_event_cb(b,prompt_click,LV_EVENT_CLICKED,prompts+i);}

 h->bar=box(h->root,66,349,334,58,0x202126,29);
 h->plus=box(h->bar,7,10,38,38,0,19);lv_obj_add_flag(h->plus,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->plus,plus_event,LV_EVENT_CLICKED,h);
 text(h->plus,LV_SYMBOL_PLUS,0,10,38,&font16,0xF1F2F6,LV_TEXT_ALIGN_CENTER);

 h->input=lv_textarea_create(h->bar);lv_obj_remove_style_all(h->input);lv_obj_set_pos(h->input,51,13);lv_obj_set_size(h->input,176,32);
 lv_obj_set_style_bg_opa(h->input,LV_OPA_TRANSP,0);lv_obj_set_style_text_font(h->input,&font16,0);lv_obj_set_style_text_color(h->input,col(0xF5F5F7),0);
 lv_obj_set_style_text_color(h->input,col(0x8E9099),LV_PART_TEXTAREA_PLACEHOLDER);lv_obj_set_style_pad_top(h->input,5,0);lv_obj_set_style_pad_left(h->input,2,0);
 lv_textarea_set_one_line(h->input,true);lv_textarea_set_max_length(h->input,512);lv_textarea_set_placeholder_text(h->input,rio_ui_i18n::caption("Message RIO..."));
 lv_obj_add_event_cb(h->input,input_event,LV_EVENT_ALL,h);

 h->mic=box(h->bar,232,10,38,38,0,19);lv_obj_add_flag(h->mic,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->mic,mic_event,LV_EVENT_ALL,h);
 text(h->mic,LV_SYMBOL_AUDIO,0,10,38,&font16,0xE8E7ED,LV_TEXT_ALIGN_CENTER);
 h->send=box(h->bar,275,9,40,40,0xA8C7FA,20);lv_obj_add_flag(h->send,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->send,send_event,LV_EVENT_CLICKED,h);
 h->send_label=text(h->send,LV_SYMBOL_UP,0,10,40,&font18,0x0B2036,LV_TEXT_ALIGN_CENTER);

 // A bounded native Pinyin composer uses a font-matched offline dictionary.
 // Unlike the optional LVGL IME, uncommitted Latin syllables stay separate
 // from the draft; a six-character limit and explicit candidate selection
 // make it safe with physical keys, long presses, and session changes.
 h->ime_row=box(h->root,48,262,370,38,0x222328,18);
 h->lang=box(h->ime_row,3,3,42,32,0x424957,16);lv_obj_add_flag(h->lang,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->lang,language_event,LV_EVENT_CLICKED,h);
 h->lang_label=text(h->lang,"EN",0,5,42,&font16,0xF1F2F6,LV_TEXT_ALIGN_CENTER);
 h->pinyin_label=text(h->ime_row,"English",52,10,62,&font14,0xC6C7CC);lv_label_set_long_mode(h->pinyin_label,LV_LABEL_LONG_DOT);
 h->prev=box(h->ime_row,114,3,27,32,0x34363F,13);lv_obj_add_flag(h->prev,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->prev,candidate_event,LV_EVENT_CLICKED,h);
 text(h->prev,LV_SYMBOL_LEFT,0,8,27,&font14,0xE8E7ED,LV_TEXT_ALIGN_CENTER);
 for(unsigned i=0;i<4;++i){h->candidate[i]=box(h->ime_row,143+47*i,3,43,32,0x363A44,12);
  lv_obj_add_flag(h->candidate[i],LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->candidate[i],candidate_event,LV_EVENT_CLICKED,h);
  h->candidate_label[i]=text(h->candidate[i],"",0,4,43,&font18,0xF3F4FA,LV_TEXT_ALIGN_CENTER);}
 h->next=box(h->ime_row,334,3,32,32,0x34363F,13);lv_obj_add_flag(h->next,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(h->next,candidate_event,LV_EVENT_CLICKED,h);
 text(h->next,LV_SYMBOL_RIGHT,0,8,32,&font14,0xE8E7ED,LV_TEXT_ALIGN_CENTER);
 h->keyboard=lv_keyboard_create(h->root);lv_obj_align(h->keyboard,LV_ALIGN_TOP_LEFT,14,302);lv_obj_set_size(h->keyboard,438,150);
 lv_obj_set_style_bg_color(h->keyboard,col(0x1D1E23),0);lv_obj_set_style_radius(h->keyboard,22,0);lv_obj_set_style_pad_all(h->keyboard,5,0);lv_obj_set_style_pad_row(h->keyboard,4,0);lv_obj_set_style_pad_column(h->keyboard,4,0);
 lv_obj_set_style_bg_color(h->keyboard,col(0x353740),LV_PART_ITEMS);lv_obj_set_style_text_color(h->keyboard,col(0xF3F4FA),LV_PART_ITEMS);
 lv_obj_set_style_text_font(h->keyboard,&font14,LV_PART_ITEMS);lv_obj_set_style_radius(h->keyboard,10,LV_PART_ITEMS);
 lv_keyboard_set_map(h->keyboard,LV_KEYBOARD_MODE_TEXT_LOWER,lower_map,key_ctrl);
 lv_keyboard_set_map(h->keyboard,LV_KEYBOARD_MODE_TEXT_UPPER,upper_map,key_ctrl);
 lv_keyboard_set_map(h->keyboard,LV_KEYBOARD_MODE_SPECIAL,special_map,key_ctrl);
 lv_keyboard_set_textarea(h->keyboard,h->input);
 // Replace the keyboard's default callback so Pinyin input never commits
 // Latin keys prematurely; English mode delegates to the normal LVGL handler.
 lv_obj_remove_event_cb(h->keyboard,lv_keyboard_def_event_cb);
 lv_obj_add_event_cb(h->keyboard,keyboard_event,LV_EVENT_ALL,h);show(h->keyboard,false);ime_refresh(h);

 if(model)rio_chat_refresh(h->root,model);return h->root;
}

extern "C" void rio_chat_refresh(lv_obj_t* view,const RioModel* model){
 if(!view||!model)return;auto* h=static_cast<ChatView*>(lv_obj_get_user_data(view));if(!h)return;
 lv_label_set_text(h->clock,model->time);
 h->brief_enabled=model->online&&!model->demo&&!model->chat_busy&&!model->approval_valid&&!model->chat_draft[0];
 if(h->session_revision!=model->chat_session_revision){h->saving=false;close_panel(h);}
 if(h->saving&&!model->chat_busy){
  h->saving=false;
  if(!std::strcmp(model->chat_status,"Saved"))close_panel(h);
  else if(h->panel)lv_label_set_text(h->note,rio_ui_i18n::caption("Save failed · Retry"));
 }
 lv_label_set_text(h->status,model->demo?"Demo":model->chat_model[0]?model->chat_model:rio_ui_i18n::caption("Gateway"));
 lv_obj_set_style_bg_color(h->avatar_status,lv_color_hex(model->online?0x26C990:model->demo?0xE5AD48:0x969AA5),0);
 lv_obj_remove_state(h->send,LV_STATE_USER_1);if(model->chat_busy)lv_obj_add_state(h->send,LV_STATE_USER_1);
 lv_label_set_text(h->send_label,model->chat_busy?LV_SYMBOL_CLOSE:LV_SYMBOL_UP);

 if(h->session_revision!=model->chat_session_revision){
  h->session_revision=model->chat_session_revision;ime_clear(h);keyboard_set(h,false);h->prompts_open=false;show(h->prompts,false);
 }
 if(std::strcmp(lv_textarea_get_text(h->input),model->chat_draft)!=0){
  h->updating_input=true;lv_textarea_set_text(h->input,model->chat_draft);h->updating_input=false;
 }
 uint32_t sig=signature(model);
 if(sig!=h->signature){
  const int old_y=lv_obj_get_scroll_y(h->scroll);const bool at_end=lv_obj_get_scroll_bottom(h->scroll)<=12;h->signature=sig;lv_obj_clean(h->scroll);
  if(!model->approval_valid)add_card(h,model);
  if(!model->chat_count){
   if(!model->approval_valid&&!model->chat_draft[0]){
    if(!model->task_count){
     auto* intro=box(h->scroll,0,0,342,86,0,0);
     text(intro,rio_ui_i18n::caption("What's next?"),0,13,342,&font20,0xF5F5F7,LV_TEXT_ALIGN_CENTER);
     text(intro,model->demo?"Demo mode · Local controls only":model->online?rio_ui_i18n::caption("Tasks, reminders and unread alerts"):"Offline · Local controls only",
          0,47,342,&font16,0xAEB7CA,LV_TEXT_ALIGN_CENTER);
    }
    shortcuts(h,model);
   }
  }else{
   // Keep the latest request and its answer together on the round screen.
   for(uint8_t i=0;i<model->chat_count;++i)add_bubble(h,model->chat[i].role,model->chat[i].text);
  }
  if(model->chat_busy&&!model->profile_busy)pending_card(h,model);
  if(model->approval_valid)add_card(h,model);
  lv_obj_update_layout(h->scroll);lv_obj_scroll_to_y(h->scroll,at_end?100000:old_y,LV_ANIM_OFF);
 }
}

extern "C" void rio_chat_scroll(lv_obj_t* view,int delta){
 if(!view)return;auto* h=static_cast<ChatView*>(lv_obj_get_user_data(view));if(!h)return;
 lv_obj_scroll_by(h->scroll,0,delta>0?-72:72,LV_ANIM_ON);
}
extern "C" void rio_chat_focus_input(lv_obj_t* view){
 if(!view)return;auto* h=static_cast<ChatView*>(lv_obj_get_user_data(view));if(!h)return;
 if(h->panel)return;lv_obj_add_state(h->input,LV_STATE_FOCUSED);keyboard_set(h,true);
}
