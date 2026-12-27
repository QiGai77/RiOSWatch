#include "rio_miniapps.h"
#include "rio_theme.h"
#include <cstring>
#include <cstdio>
#include <algorithm>
#if __has_include("rio_font_cjk.h")
#include "rio_font_cjk.h"
#endif
namespace {
RioMiniRegistry registry;
enum class Mode{List,Install,Running,Remove};Mode mode=Mode::List;
uint8_t selected=0,list_page=0;int lhs=0,rhs=0,op=0;
bool dirty=true;char message[80]{};lv_obj_t* view=nullptr;
RioMiniBack back_cb=nullptr;void* back_ctx=nullptr;
void status(const char* msg){std::snprintf(message,sizeof message,"%s",msg?msg:"");dirty=true;}
const char* kind(RioMiniKind k){switch(k){case RioMiniKind::Counter:return "Counter";case RioMiniKind::Card:return "Quick card";case RioMiniKind::Calculator:return "Calculator";}return "Unavailable";}
const lv_font_t* font(const lv_font_t* f){
#if __has_include("rio_font_cjk.h")
 static lv_font_t a=lv_font_montserrat_16,b=lv_font_montserrat_18,c=lv_font_montserrat_24;
 a.fallback=b.fallback=c.fallback=&rio_font_cjk;
 if(f==&lv_font_montserrat_16)return &a;if(f==&lv_font_montserrat_18)return &b;if(f==&lv_font_montserrat_24)return &c;
#endif
 return f;
}
lv_obj_t* label(lv_obj_t* p,const char* s,int x,int y,int w,const lv_font_t* f,uint32_t c,bool wrap=false){
 auto*l=lv_label_create(p);lv_obj_set_width(l,w);lv_label_set_long_mode(l,wrap?LV_LABEL_LONG_MODE_WRAP:LV_LABEL_LONG_MODE_DOTS);lv_label_set_text(l,s);
 lv_obj_set_style_text_font(l,font(f),0);lv_obj_set_style_text_color(l,rio_theme::color(c),0);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_pos(l,x,y);return l;}
void action(lv_event_t* e){
 unsigned a=(unsigned)(uintptr_t)lv_event_get_user_data(e);
 if(a==0){if(!rio_miniapps_back()&&back_cb)back_cb(back_ctx);return;}
 if(a==1&&registry.offer()){mode=Mode::Install;status("");return;}
 if(a==2&&mode==Mode::Install){if(registry.install()){mode=Mode::List;status("Installed");}else status("Install not committed");return;}
 if(a==3&&mode==Mode::Install){registry.reject();mode=Mode::List;status("Import cancelled");return;}
 if(a==4&&mode==Mode::Running){mode=Mode::Remove;status("");return;}
 if(a==5&&mode==Mode::Remove){if(registry.remove(selected)){mode=Mode::List;list_page=0;status("Removed");}else status("Removal not committed");return;}
 if(a==6&&mode==Mode::Remove){mode=Mode::Running;status("");return;}
 if(a>=100&&a<106&&mode==Mode::List){unsigned i=a-100;if(i<registry.count()){selected=i;mode=Mode::Running;lhs=rhs=op=0;status("");}return;}
 if(a==7&&mode==Mode::List&&list_page){--list_page;dirty=true;return;}
 if(a==8&&mode==Mode::List&&(list_page+1)*3<registry.count()){++list_page;dirty=true;return;}
 auto*r=registry.at(selected);if(mode!=Mode::Running||!r)return;
 if(r->manifest.kind==RioMiniKind::Counter){uint32_t value=r->state;if(a==10&&value<9999)++value;else if(a==11&&value>0)--value;else if(a==12)value=0;else return;
  if(!registry.set_counter(selected,value))status("Save failed");else status("");
 }else if(r->manifest.kind==RioMiniKind::Calculator){
  if(a==20)lhs=std::min(lhs+1,999);else if(a==21)lhs=std::max(lhs-1,-999);else if(a==22)rhs=std::min(rhs+1,999);else if(a==23)rhs=std::max(rhs-1,-999);else if(a==24)op=(op+1)%4;dirty=true;
 }
}
lv_obj_t* button(lv_obj_t* p,const char* s,int x,int y,int w,int h,uint32_t c,unsigned opid){
 auto*b=lv_button_create(p);lv_obj_set_pos(b,x,y);lv_obj_set_size(b,w,h);lv_obj_set_style_radius(b,22,0);lv_obj_set_style_bg_color(b,rio_theme::color(c),0);
 lv_obj_set_style_border_width(b,0,0);lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_pad_all(b,0,0);auto*l=label(b,s,0,0,w,&lv_font_montserrat_16,0xE9ECFA);lv_obj_center(l);lv_obj_add_event_cb(b,action,LV_EVENT_CLICKED,(void*)(uintptr_t)opid);return b;}
void destroyed(lv_event_t*){view=nullptr;}
}
bool rio_miniapps_configure(const RioMiniConfig& c){mode=Mode::List;dirty=true;return registry.configure(c);}
void rio_miniapps_reset(){registry.reset();mode=Mode::List;selected=0;list_page=0;lhs=rhs=op=0;message[0]=0;dirty=true;}
bool rio_miniapps_offer(const uint8_t* p,size_t n){bool ok=registry.stage(p,n);status(ok?"Signed package ready":"Package rejected");return ok;}
void rio_miniapps_enter(RioMiniBack b,void* c){back_cb=b;back_ctx=c;mode=Mode::List;list_page=0;dirty=true;status("");}
void rio_miniapps_leave(){mode=Mode::List;back_cb=nullptr;back_ctx=nullptr;dirty=true;}
bool rio_miniapps_back(){if(mode==Mode::List)return false;if(mode==Mode::Install)mode=Mode::List;else if(mode==Mode::Remove)mode=Mode::Running;else mode=Mode::List;status("");return true;}
uint8_t rio_miniapps_count(){return registry.count();}
bool rio_miniapps_counter(const char* id,uint32_t* v){if(!id||!v)return false;for(unsigned i=0;i<registry.count();i++){auto*r=registry.at(i);if(r->manifest.kind==RioMiniKind::Counter&&!strcmp(id,r->manifest.id)){*v=r->state;return true;}}return false;}
lv_obj_t* rio_miniapps_create(lv_obj_t* p){view=lv_obj_create(p);lv_obj_set_size(view,466,466);lv_obj_set_pos(view,0,0);lv_obj_remove_flag(view,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_pad_all(view,0,0);lv_obj_set_style_radius(view,0,0);lv_obj_set_style_border_width(view,0,0);lv_obj_set_style_bg_color(view,rio_theme::color(0x000000),0);lv_obj_add_event_cb(view,destroyed,LV_EVENT_DELETE,nullptr);dirty=true;rio_miniapps_refresh(view);return view;}
void rio_miniapps_refresh(lv_obj_t* root){if(!root||root!=view||!dirty)return;lv_obj_clean(root);dirty=false;char buf[100];
 if(mode==Mode::List){
  label(root,"Mini apps",83,41,300,&lv_font_montserrat_28,0xEDF0FC);std::snprintf(buf,sizeof buf,"%u / %u installed",registry.count(),RIO_MINI_MAX);label(root,buf,83,80,300,&lv_font_montserrat_16,0xA9B3CD);
  if(!registry.ready()){
   label(root,LV_SYMBOL_LIST,187,149,92,&lv_font_montserrat_40,0xA2D9D1);
   label(root,"Setup required",80,217,306,&lv_font_montserrat_28,0xF6F3F8);
   label(root,"Configure trusted key and storage",80,259,306,&lv_font_montserrat_20,0xA5A2AA,true);
  }else if(!registry.count()){
   label(root,LV_SYMBOL_LIST,187,149,92,&lv_font_montserrat_40,0xA2D9D1);
   label(root,"No installed apps",80,217,306,&lv_font_montserrat_24,0xF6F3F8);
   label(root,"Import an owner-signed app",80,254,306,&lv_font_montserrat_18,0xA5A2AA,true);
  }
  for(unsigned i=0;i<3&&list_page*3+i<registry.count();i++){
   unsigned idx=list_page*3+i;auto*r=registry.at(idx);auto*b=button(root,"",74,111+63*i,318,56,0x283246,100+idx);
   auto*l=lv_obj_get_child(b,0);lv_label_set_text(l,r->manifest.title);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_LEFT,0);lv_obj_set_pos(l,58,8);lv_obj_set_width(l,244);
   label(b,r->manifest.kind==RioMiniKind::Counter?"01":r->manifest.kind==RioMiniKind::Card?"02":"03",9,19,44,&lv_font_montserrat_16,0xAAC6FF);
   auto*k=label(b,kind(r->manifest.kind),58,32,230,&lv_font_montserrat_12,0xB6BED2);lv_obj_set_style_text_align(k,LV_TEXT_ALIGN_LEFT,0);
  }
  if(registry.offer())button(root,"Review import",116,313,234,50,0x465B89,1);
  if(list_page)button(root,LV_SYMBOL_LEFT,74,368,52,40,0x2B374D,7);
  if((list_page+1)*3<registry.count())button(root,LV_SYMBOL_RIGHT,340,368,52,40,0x2B374D,8);
 }else if(mode==Mode::Install){
  auto*r=registry.offer();label(root,"Install application",70,45,326,&lv_font_montserrat_24,0xEDF0FC);
  if(r){bool replacement=false;for(unsigned i=0;i<registry.count();i++)if(!strcmp(registry.at(i)->manifest.id,r->manifest.id))replacement=true;
   label(root,r->manifest.title,72,98,322,&lv_font_montserrat_24,0xC5D5FF);label(root,r->manifest.id,85,137,296,&lv_font_montserrat_14,0xA9B3CD);
   label(root,"Signature verified / trusted key",76,169,314,&lv_font_montserrat_16,0xAFC7FF);
   label(root,r->manifest.permissions?"Permission: local counter state":"Permission: none",78,204,310,&lv_font_montserrat_18,0xDDE5F6);
   label(root,"No network, files or device access",78,235,310,&lv_font_montserrat_14,0xA9B3CD);
   label(root,replacement?"Replace app and reset local data.":r->manifest.body,82,260,302,&lv_font_montserrat_14,0xC8D1EA,true);
   button(root,"Cancel",81,346,144,48,0x3A3846,3);button(root,replacement?"Replace":"Install",241,346,144,48,0x536A9B,2);}
 }else{
  auto*r=registry.at(selected);if(!r){mode=Mode::List;dirty=true;return;}label(root,r->manifest.title,74,44,318,&lv_font_montserrat_24,0xEDF0FC);
  if(mode==Mode::Remove){label(root,"Uninstall this app?",78,147,310,&lv_font_montserrat_24,0xE9C5C5);label(root,"Local app data will be removed.",79,201,308,&lv_font_montserrat_16,0xA9B3CD,true);
   button(root,"Cancel",82,346,142,48,0x3A3846,6);button(root,"Remove",242,346,142,48,0x79434D,5);
  }else{
   if(r->manifest.kind==RioMiniKind::Counter){std::snprintf(buf,sizeof buf,"%u",r->state);label(root,buf,83,128,300,&lv_font_montserrat_48,0xC7D9FF);
    button(root,"−",79,215,86,58,0x324263,11);button(root,"+",301,215,86,58,0x4A638F,10);button(root,"Reset",169,287,128,44,0x303A50,12);label(root,"Saved locally",83,190,300,&lv_font_montserrat_14,0xA9B3CD);
   }else if(r->manifest.kind==RioMiniKind::Card){label(root,r->manifest.body,82,130,302,&lv_font_montserrat_24,0xDCE5FA,true);label(root,"Offline card",83,304,300,&lv_font_montserrat_14,0xA9B3CD);
   }else{const char* sym[]={"+","−","×","÷"};std::snprintf(buf,sizeof buf,"%d %s %d",lhs,sym[op],rhs);label(root,buf,80,110,306,&lv_font_montserrat_28,0xC7D9FF);
    if(op==3&&!rhs)std::snprintf(buf,sizeof buf,"Undefined");else std::snprintf(buf,sizeof buf,"%d",op==0?lhs+rhs:op==1?lhs-rhs:op==2?lhs*rhs:lhs/rhs);
    label(root,buf,80,166,306,&lv_font_montserrat_32,0xEDF0FC);button(root,"A−",80,228,75,46,0x33435D,21);button(root,"A+",163,228,75,46,0x33435D,20);button(root,"B−",246,228,66,46,0x33435D,23);button(root,"B+",318,228,66,46,0x33435D,22);button(root,"Operation",151,286,164,44,0x465B89,24);
   }
   button(root,"Uninstall",160,354,146,43,0x483846,4);
  }
 }
 if(message[0])label(root,message,74,mode==Mode::List?383:401,318,&lv_font_montserrat_14,0xC0CAE1);
 button(root,"Back",157,403,152,44,0x303136,0);
}
