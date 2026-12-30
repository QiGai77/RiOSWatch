#include "rio_ui_fonts.h"
#include "rio_documents.h"
#include "rio_theme.h"
#include "rio_app.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_26)
#include "rio_chat_text.h"
#if __has_include("src/misc/cache/instance/lv_image_cache.h")
#if __has_include("src/misc/cache/instance/lv_image_cache.h")
#include "src/misc/cache/instance/lv_image_cache.h"
#else
#include "misc/cache/instance/lv_image_cache.h"
#endif
#else
#include "misc/cache/instance/lv_image_cache.h"
#endif
#if __has_include("rio_font_cjk.h")
#include "rio_font_cjk.h"
#endif
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif
namespace {
enum class Mode {Offline,Directory,Document};
Mode mode=Mode::Offline;uint32_t epoch=0,counter=0,remaining=0;
RioDocRequest pending{};RioDocList listing{};RioDocManifest doc{};RioDocSummary summary{};
bool summary_view=false,summary_ready=false;
bool active=false,resource=true,dirty=true,ready=false,fullscreen=false,chrome=false;lv_point_t start_point{};bool have_start=false;uint16_t page=0,size=240;uint8_t zoom=1,tile_x=0,tile_y=0;unsigned selected=0;int page_direction=1;
char rootid[33]{},status[96]{};RioDocDispatch dispatch=nullptr;RioDocBack back=nullptr;void* ctx=nullptr;
lv_obj_t *view=nullptr,*picture=nullptr,*summary_scroll=nullptr,*clock_label=nullptr;lv_image_dsc_t image{};
uint8_t* pixels=nullptr;size_t cap=0;
template<size_t N> bool text(char(&dst)[N],const char* v){if(!v||strnlen(v,N)>=N)return false;std::strcpy(dst,v);return true;}
bool ident(const char* s,bool empty=false){if(!s)return false;size_t n=strnlen(s,33);if(!n)return empty;if(n!=32)return false;for(unsigned i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
bool digest(const char* s){if(!s||strnlen(s,65)!=64)return false;for(unsigned i=0;i<64;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
bool label_ok(const char* s,size_t n){return s&&strnlen(s,n)<n&&*s;}
void msg(const char* s){std::snprintf(status,sizeof status,"%s",s?s:"Unavailable");dirty=true;}
void clear_picture(){
 if(picture){lv_obj_delete(picture);picture=nullptr;}
 if(ready)lv_image_cache_drop(&image);
 ready=false;image={};dirty=true;
}
void release(){clear_picture();
#if defined(ARDUINO_ARCH_ESP32)
 heap_caps_free(pixels);
#else
 std::free(pixels);
#endif
 pixels=nullptr;cap=0;
}
bool allocate(size_t n){if(cap>=n)return true;release();
#if defined(ARDUINO_ARCH_ESP32)
 pixels=(uint8_t*)heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
 pixels=(uint8_t*)std::malloc(n);
#endif
 cap=pixels?n:0;return pixels!=nullptr;}
bool same(const RioDocRequest* r){return r&&active&&pending.op!=RIO_DOC_NONE&&r->epoch==epoch&&r->nonce==pending.nonce&&r->op==pending.op&&r->resource==pending.resource&&r->task==pending.task&&r->attachment==pending.attachment&&r->page==pending.page&&r->size==pending.size&&r->zoom==pending.zoom&&r->x==pending.x&&r->y==pending.y&&!strcmp(r->node,pending.node);}
void issue(RioDocOp op,const char* node=nullptr,uint16_t p=0){
 if(!active||!epoch||!dispatch||counter==UINT32_MAX){msg("Connect RIO gateway");return;}
 pending={};pending.epoch=epoch;pending.nonce=++counter;pending.op=op;pending.resource=resource;pending.task=doc.task;pending.attachment=doc.attachment;
 if(node)text(pending.node,node);pending.page=p;pending.size=size;pending.zoom=zoom;pending.x=tile_x;pending.y=tile_y;
 remaining=(op==RIO_DOC_OPEN||op==RIO_DOC_MANIFEST)?35000:15000;
 if(op==RIO_DOC_PAGE)clear_picture();msg(op==RIO_DOC_OPEN||op==RIO_DOC_MANIFEST?"Opening document…":"Loading…");
 dispatch(pending.nonce,ctx);
}
void ask_page(){issue(RIO_DOC_PAGE,nullptr,page);}
void normal_view(){fullscreen=false;chrome=false;size=zoom==1?240:320;ask_page();}
void open_summary(){if(!doc.pages||pending.op||fullscreen)return;summary_view=true;summary_ready=false;summary={};issue(RIO_DOC_SUMMARY);}
void close_summary(){summary_view=summary_ready=false;summary={};if(pending.op==RIO_DOC_SUMMARY){pending={};remaining=0;release();}msg("");if(!ready&&!pending.op)ask_page();}
void full_view(){fullscreen=true;chrome=false;size=466;ask_page();}
void set_zoom(int z){zoom=uint8_t(std::clamp(z,1,3));tile_x=tile_y=0;size=fullscreen?466:zoom==1?240:320;ask_page();}
void next_page(int delta){int p=int(page)+delta;if(p>=0&&p<doc.pages){page=uint16_t(p);tile_x=tile_y=0;ask_page();}}
void image_touch(lv_event_t* e){
 if(mode!=Mode::Document||!doc.pages)return;
 auto ev=lv_event_get_code(e);lv_indev_t* indev=lv_indev_active();if(!indev)return;
 lv_point_t pt{};lv_indev_get_point(indev,&pt);
 if(ev==LV_EVENT_PRESSED){start_point=pt;have_start=true;return;}
 if(ev!=LV_EVENT_RELEASED||!have_start)return;have_start=false;
 int dx=pt.x-start_point.x,dy=pt.y-start_point.y;
 if(!fullscreen){if(std::abs(dx)<24&&std::abs(dy)<24)full_view();return;}
 if(std::max(std::abs(dx),std::abs(dy))<24){chrome=!chrome;dirty=true;return;}
 if(zoom==1){next_page((std::abs(dx)>=std::abs(dy)?dx:dy)<0?1:-1);return;}
 int x=tile_x,y=tile_y;
 if(std::abs(dx)>=std::abs(dy))x+=dx<0?1:-1;else y+=dy<0?1:-1;
 x=std::clamp(x,0,int(zoom)-1);y=std::clamp(y,0,int(zoom)-1);
 if(x!=tile_x||y!=tile_y){tile_x=uint8_t(x);tile_y=uint8_t(y);ask_page();}
}
void attach_touch(lv_obj_t* o){lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_event_cb(o,image_touch,LV_EVENT_PRESSED,nullptr);lv_obj_add_event_cb(o,image_touch,LV_EVENT_RELEASED,nullptr);}
void dir(const char* id,uint16_t p){if(!ident(id))return;page_direction=(!strcmp(id,listing.id)&&p<listing.page)?-1:1;mode=Mode::Directory;issue(RIO_DOC_LIST,id,p);}
void finish(){pending={};remaining=0;msg("");}
const char* icon(RioDocKind k){switch(k){case RIO_DOC_DIR:return LV_SYMBOL_DIRECTORY;case RIO_DOC_IMAGE:return LV_SYMBOL_IMAGE;case RIO_DOC_PDF:return "PDF";case RIO_DOC_WORD:return "DOC";case RIO_DOC_SLIDES:return "PPT";case RIO_DOC_SHEET:return "XLS";case RIO_DOC_CODE:return "</>";case RIO_DOC_TEXT:return "TXT";default:return LV_SYMBOL_FILE;}}
void row_click(lv_event_t* e){unsigned i=(unsigned)(uintptr_t)lv_event_get_user_data(e);if(mode!=Mode::Directory||pending.op||i>=listing.count)return;
 auto& r=listing.entries[i];if(r.kind==RIO_DOC_DIR)dir(r.id,0);else if(r.previewable){resource=true;issue(RIO_DOC_OPEN,r.id);}else msg("Format unavailable");}
void action(lv_event_t* e){unsigned a=(unsigned)(uintptr_t)lv_event_get_user_data(e);
 if(a==0){if(!rio_documents_back()&&back)back(ctx);return;}
 if(!active||mode==Mode::Offline)return;
 if(mode==Mode::Directory){if(pending.op)return;if(a==1&&listing.page)dir(listing.id,listing.page-1);if(a==2&&listing.page+1<listing.pages)dir(listing.id,listing.page+1);return;}
 if(summary_view){if(a==6)close_summary();return;}
 if(a==6){open_summary();return;}
 if(a==1)next_page(-1);
 else if(a==2)next_page(1);
 else if(a==3)set_zoom(zoom==3?1:zoom+1);
 else if(a==4&&zoom>1){tile_x=(tile_x+1)%zoom;if(tile_x==0)tile_y=(tile_y+1)%zoom;ask_page();}
 else if(a==5&&doc.pages){if(fullscreen)normal_view();else full_view();}
}
const lv_font_t* localized(const lv_font_t* f){return rio_ui_fonts::legacy_size(f);}

lv_obj_t* label(lv_obj_t* parent,const char* s,int x,int y,int w,const lv_font_t* f,uint32_t color){
 auto*l=lv_label_create(parent);lv_obj_set_width(l,w);lv_label_set_long_mode(l,LV_LABEL_LONG_MODE_DOTS);lv_label_set_text(l,s);lv_obj_set_style_text_font(l,localized(f),0);lv_obj_set_style_text_color(l,rio_theme::color(color),0);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_pos(l,x,y);lv_obj_set_height(l,lv_font_get_line_height(localized(f))+1);return l;
}
lv_obj_t* button(lv_obj_t* p,const char* s,int x,int y,int w,int h,uint32_t color,unsigned op){
 auto*b=lv_button_create(p);lv_obj_set_pos(b,x,y);lv_obj_set_size(b,w,h);lv_obj_set_style_radius(b,23,0);lv_obj_set_style_bg_color(b,rio_theme::color(color),0);lv_obj_set_style_border_width(b,0,0);lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_pad_all(b,0,0);
 auto*l=label(b,s,0,0,w,&lv_font_montserrat_16,0xE5E8F3);lv_obj_center(l);
 lv_obj_add_event_cb(b,action,LV_EVENT_CLICKED,(void*)(uintptr_t)op);return b;
}
void directory_gesture(lv_event_t*){
 if(mode!=Mode::Directory||pending.op)return;
 auto* indev=lv_indev_active();if(!indev)return;auto d=lv_indev_get_gesture_dir(indev);
 if(d==LV_DIR_LEFT||d==LV_DIR_TOP||d==LV_DIR_RIGHT||d==LV_DIR_BOTTOM){
  rio_documents_turn((d==LV_DIR_LEFT||d==LV_DIR_TOP)?1:-1);
  lv_indev_wait_release(indev);
 }
}
void destroyed(lv_event_t*){view=nullptr;picture=nullptr;summary_scroll=nullptr;clock_label=nullptr;}
}
extern "C" {
void rio_documents_enter(uint32_t ep,RioDocDispatch cb,RioDocBack b,void* c){rio_documents_close();active=true;epoch=ep;dispatch=cb;back=b;ctx=c;resource=true;mode=ep?Mode::Directory:Mode::Offline;msg(ep?"Loading…":"Connect RIO gateway");if(ep)issue(RIO_DOC_ROOT);}
void rio_documents_enter_attachment(uint32_t ep,uint32_t task,uint32_t aid,RioDocDispatch cb,RioDocBack b,void* c){rio_documents_close();active=true;epoch=ep;dispatch=cb;back=b;ctx=c;resource=false;doc.task=task;doc.attachment=aid;mode=ep?Mode::Document:Mode::Offline;msg(ep?"Opening document…":"Connect RIO gateway");if(ep&&task&&aid)issue(RIO_DOC_MANIFEST);}
void rio_documents_close(){active=false;pending={};epoch=remaining=0;listing={};selected=0;page_direction=1;doc={};summary={};summary_view=summary_ready=false;summary_scroll=nullptr;rootid[0]=0;page=tile_x=tile_y=0;zoom=1;size=240;fullscreen=chrome=have_start=false;resource=true;mode=Mode::Offline;dispatch=nullptr;back=nullptr;ctx=nullptr;release();}
void rio_documents_tick(uint32_t ms){if(remaining){if(ms>=remaining){if(pending.op==RIO_DOC_SUMMARY)release();pending={};remaining=0;msg("Request timed out");}else remaining-=ms;}}
bool rio_documents_pending(uint32_t ep,uint32_t nonce,RioDocRequest* out){if(!out||!active||!pending.op||ep!=epoch||nonce!=pending.nonce)return false;*out=pending;return true;}
bool rio_documents_root_result(const RioDocRequest* r,const char* id){if(!same(r)||r->op!=RIO_DOC_ROOT||!ident(id))return false;text(rootid,id);finish();dir(rootid,0);return true;}
bool rio_documents_list_result(const RioDocRequest* r,const RioDocList* v){if(!same(r)||r->op!=RIO_DOC_LIST||!v||!ident(v->id)||strcmp(v->id,r->node)||!ident(v->parent,true)||v->page!=r->page||!v->pages||v->page>=v->pages||v->total>512||v->count>RIO_DOC_ROWS)return false;
 for(unsigned i=0;i<v->count;i++){auto& a=v->entries[i];if(!ident(a.id)||!label_ok(a.name,sizeof a.name)||a.kind>RIO_DOC_OTHER)return false;for(unsigned j=0;j<i;j++)if(!strcmp(a.id,v->entries[j].id))return false;}
 listing=*v;selected=(page_direction<0&&v->count)?v->count-1:0;mode=Mode::Directory;finish();return true;}
bool rio_documents_manifest_result(const RioDocRequest* r,const RioDocManifest* v){if(!same(r)||(r->op!=RIO_DOC_OPEN&&r->op!=RIO_DOC_MANIFEST)||!v||!v->task||!v->attachment||!v->pages||v->pages>64||!digest(v->sha256)||!label_ok(v->name,sizeof v->name)||v->kind>RIO_DOC_OTHER)return false;
 if(r->op==RIO_DOC_MANIFEST&&(v->task!=r->task||v->attachment!=r->attachment))return false;
 doc=*v;summary={};summary_view=summary_ready=false;mode=Mode::Document;page=tile_x=tile_y=0;zoom=1;size=240;fullscreen=chrome=false;finish();ask_page();return true;}
bool rio_documents_summary_result(const RioDocRequest* r,const RioDocSummary* v){
 if(!same(r)||r->op!=RIO_DOC_SUMMARY||!summary_view||!v||v->task!=doc.task||v->attachment!=doc.attachment||v->pages!=doc.pages||v->kind!=doc.kind||!digest(v->sha256)||strcmp(v->sha256,doc.sha256)||!memchr(v->snippet,0,sizeof v->snippet))return false;
 RioDocSummary clean=*v;
 if(rio_chat_text::copy(clean.snippet,sizeof clean.snippet,v->snippet,false,true)!=rio_chat_text::Copy::Complete)return false;
 summary=clean;summary_ready=true;finish();return true;
}
bool rio_documents_frame_result(const RioDocRequest* r,const RioDocFrame* f,const uint8_t* raw){if(!same(r)||r->op!=RIO_DOC_PAGE||!f||!raw||!f->sha_verified||f->task!=r->task||f->attachment!=r->attachment||f->page!=r->page||f->pages!=doc.pages||f->zoom!=r->zoom||f->x!=r->x||f->y!=r->y||f->width!=r->size||f->height!=r->size||f->bytes!=uint32_t(r->size)*r->size*2)return false;
 if(!allocate(f->bytes)){finish();msg("Display memory unavailable");return false;}
 clear_picture();memcpy(pixels,raw,f->bytes);image={};image.header.magic=LV_IMAGE_HEADER_MAGIC;image.header.cf=LV_COLOR_FORMAT_RGB565;image.header.w=f->width;image.header.h=f->height;image.header.stride=f->width*2;image.data_size=f->bytes;image.data=pixels;ready=true;finish();return true;}
bool rio_documents_error(const RioDocRequest* r,const char* s){if(!same(r))return false;
 // A summary may be rejected because the attachment disappeared or no longer
 // matches its manifest. Never reveal the previous page without revalidation.
 if(pending.op==RIO_DOC_SUMMARY)release();finish();msg(s?s:"Preview unavailable");return true;}
bool rio_documents_back(){if(!active)return false;if(summary_view){close_summary();return true;}if(mode==Mode::Document&&fullscreen){normal_view();return true;}if(mode==Mode::Document&&resource){clear_picture();doc={};pending={};mode=Mode::Directory;dirty=true;msg("");return true;}
 if(mode==Mode::Directory&&listing.parent[0]){dir(listing.parent,0);return true;}return false;}
bool rio_documents_turn(int delta){if(!active||!delta)return false;if(summary_view){if(summary_scroll)lv_obj_scroll_by(summary_scroll,0,delta>0?-44:44,LV_ANIM_OFF);return true;}if(mode==Mode::Directory){if(!pending.op){
 if(delta>0&&selected+1<listing.count){selected++;dirty=true;}
 else if(delta<0&&selected){selected--;dirty=true;}
 else if(delta>0&&listing.page+1<listing.pages)dir(listing.id,listing.page+1);
 else if(delta<0&&listing.page)dir(listing.id,listing.page-1);
 }return true;}if(mode==Mode::Document){if(fullscreen){int z=std::clamp(int(zoom)+(delta>0?1:-1),1,3);if(z!=zoom)set_zoom(z);}else next_page(delta>0?1:-1);return true;}return false;}
lv_obj_t* rio_documents_create(lv_obj_t* parent){view=lv_obj_create(parent);lv_obj_set_size(view,466,466);lv_obj_set_pos(view,0,0);lv_obj_remove_flag(view,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_pad_all(view,0,0);lv_obj_set_style_border_width(view,0,0);lv_obj_set_style_radius(view,LV_RADIUS_CIRCLE,0);lv_obj_set_style_clip_corner(view,true,0);lv_obj_set_style_bg_color(view,rio_theme::color(0x000000),0);lv_obj_add_event_cb(view,destroyed,LV_EVENT_DELETE,nullptr);lv_obj_add_event_cb(view,directory_gesture,LV_EVENT_GESTURE,nullptr);dirty=true;rio_documents_refresh(view);return view;}
RioDocStatus rio_documents_status(){return {active,ready,pending.op!=RIO_DOC_NONE,mode==Mode::Document,mode==Mode::Document?page:listing.page,mode==Mode::Document?doc.pages:listing.pages,doc.task,doc.attachment,resource,fullscreen,size,zoom,summary_view,summary_ready};}
void rio_documents_refresh(lv_obj_t* root){if(!root||root!=view)return;
 const auto* model=rio_app_model();
 if(!dirty){if(clock_label&&model)lv_label_set_text(clock_label,model->time);return;}
 picture=nullptr;summary_scroll=nullptr;clock_label=nullptr;lv_obj_clean(root);dirty=false;
 if(!(mode==Mode::Document&&fullscreen))clock_label=label(root,model?model->time:"--:--",160,20,146,&lv_font_montserrat_20,0xE7E7EE);
 char b[48];
 if(mode==Mode::Document&&summary_view){
  label(root,"Document summary",94,48,278,&lv_font_montserrat_24,0xF6F3F8);
  label(root,"First-page extract",83,84,300,&lv_font_montserrat_16,0xA6B0C8);
  summary_scroll=lv_obj_create(root);lv_obj_set_size(summary_scroll,326,226);lv_obj_set_pos(summary_scroll,70,113);
  lv_obj_set_style_bg_color(summary_scroll,rio_theme::color(0x181A20),0);lv_obj_set_style_radius(summary_scroll,22,0);lv_obj_set_style_border_width(summary_scroll,0,0);lv_obj_set_style_pad_all(summary_scroll,12,0);
  lv_obj_set_scroll_dir(summary_scroll,LV_DIR_VER);lv_obj_set_scrollbar_mode(summary_scroll,LV_SCROLLBAR_MODE_AUTO);
  auto* extract=lv_label_create(summary_scroll);lv_obj_set_width(extract,295);lv_label_set_long_mode(extract,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_font(extract,localized(&lv_font_montserrat_18),0);lv_obj_set_style_text_color(extract,rio_theme::color(0xF0F2FC),0);
  lv_label_set_text(extract,summary_ready?(summary.snippet[0]?summary.snippet:"No extractable text"):status[0]?status:"Loading");
  if(summary_ready&&summary.handoff_recommended)label(root,"Long document - use computer",83,352,300,&lv_font_montserrat_16,0xA6B0C8);
  button(root,"Back to page",153,398,160,48,0x303B4C,6);return;
 }
 if(mode==Mode::Document&&fullscreen){
  if(ready){picture=lv_image_create(root);lv_image_set_src(picture,&image);
   // At 1x, a whole document must fit within the circular Waveshare panel.
   // 178/256 gives a 324px logical square (inside the 466px circle), keeping
   // all four page corners visible. Zoomed tiles still use the whole display
   // and remain pannable; the original reference profile is unchanged.
   const bool fit=model&&model->device_profile==RIO_PROFILE_WAVESHARE_146&&zoom==1;
   lv_image_set_scale(picture,fit?178:256);lv_obj_center(picture);attach_touch(picture);}
  else {auto* cover=lv_obj_create(root);lv_obj_set_size(cover,466,466);lv_obj_set_pos(cover,0,0);lv_obj_set_style_bg_opa(cover,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(cover,0,0);attach_touch(cover);}
  if(chrome){
   button(root,"Exit full",164,26,138,44,0x2C3548,5);
   if(page)button(root,LV_SYMBOL_LEFT,70,360,52,44,0x23252B,1);if(page+1<doc.pages)button(root,LV_SYMBOL_RIGHT,344,360,52,44,0x23252B,2);
   std::snprintf(b,sizeof b,"%u/%u  ·  %ux",page+1,doc.pages,zoom);button(root,b,131,360,204,44,0x303B4C,3);
  }
  if(status[0])label(root,status,75,210,316,&lv_font_montserrat_16,0xBBC7E2);
  if(!ready&&!pending.op)button(root,"Exit full",164,26,138,44,0x2C3548,5);
  return;
 }
 // A long filename must never acquire a second line over the page/zoom metadata.
 auto* heading=label(root,mode==Mode::Document?doc.name:"Files",104,47,258,&lv_font_montserrat_24,0xF6F3F8);
 lv_obj_set_height(heading,lv_font_get_line_height(localized(&lv_font_montserrat_24))+2);
 if(mode==Mode::Directory){
  if(listing.pages)std::snprintf(b,sizeof b,"%u files · %u/%u",listing.total,listing.page+1,listing.pages);else std::snprintf(b,sizeof b,"Authorized workspace");label(root,b,83,86,300,&lv_font_montserrat_14,0xA6B0C8);
  // Cards represent authorized directory entries, never synthetic
  // thumbnails. The selected file is drawn last, so its face remains readable.
  static const uint32_t accents[]={0xA8C7FA,0xFA8B82,0xA8C7FA,0xFFD09A,0xA6E7C3,0x9BDCED,0xA8DEC8,0xD2B9F5,0xC7CBD5};
  for(unsigned layer=0;layer<listing.count;layer++){
   unsigned i=(selected+1+layer)%listing.count;const auto& entry=listing.entries[i];
   const bool focus=i==selected;int rel=int((i+listing.count-selected)%listing.count);int d=rel%2?(rel+1)/2:-(rel/2);
   int x=159+std::clamp(d,-3,3)*37;int y=142+std::abs(d)*6;
   if(!focus){x=std::clamp(x,72,256);y+=6;}
   auto* card=lv_button_create(root);lv_obj_add_flag(card,LV_OBJ_FLAG_GESTURE_BUBBLE);lv_obj_set_pos(card,x,y);lv_obj_set_size(card,150,194);
   lv_obj_set_style_radius(card,20,0);lv_obj_set_style_bg_color(card,rio_theme::color(focus?0x222328:0x17181E),0);
   lv_obj_set_style_border_color(card,rio_theme::color(focus?accents[entry.kind]:0x34363E),0);lv_obj_set_style_border_width(card,1,0);
   lv_obj_set_style_shadow_width(card,0,0);lv_obj_set_style_pad_all(card,0,0);
   lv_obj_set_style_transform_pivot_x(card,75,0);lv_obj_set_style_transform_pivot_y(card,160,0);
   lv_obj_set_style_transform_rotation(card,focus?0:std::clamp(d*110,-320,320),0);
   auto* badge=label(card,icon(entry.kind),10,12,58,&lv_font_montserrat_20,accents[entry.kind]);lv_obj_set_style_text_align(badge,LV_TEXT_ALIGN_LEFT,0);
   auto* l=label(card,entry.name,12,140,126,&lv_font_montserrat_14,0xE5E7EE);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_LEFT,0);
   lv_obj_add_event_cb(card,row_click,LV_EVENT_CLICKED,(void*)(uintptr_t)i);
  }
  if(listing.count){
   const auto& entry=listing.entries[selected];
   auto*l=label(root,entry.name,78,354,310,&lv_font_montserrat_16,accents[entry.kind]);(void)l;
   char detail[96];if(entry.kind==RIO_DOC_DIR)std::snprintf(detail,sizeof detail,"Folder · tap to open");
   else if(entry.size>=1048576)std::snprintf(detail,sizeof detail,"%.1f MB · %s",double(entry.size)/1048576,entry.previewable?"tap to open":"No preview");
   else if(entry.size>=1024)std::snprintf(detail,sizeof detail,"%.1f KB · %s",double(entry.size)/1024,entry.previewable?"tap to open":"No preview");
   else std::snprintf(detail,sizeof detail,"%u B · %s",unsigned(entry.size),entry.previewable?"tap to open":"No preview");
   label(root,detail,83,376,300,&lv_font_montserrat_14,0x9B9EA9);
  }
  if(!listing.count&&!status[0])label(root,"Empty folder",73,208,320,&lv_font_montserrat_20,0xA6B0C8);
  if(listing.page)button(root,LV_SYMBOL_LEFT,103,395,44,36,0x222328,1);
  if(listing.page+1<listing.pages)button(root,LV_SYMBOL_RIGHT,319,395,44,36,0x222328,2);
 }else if(mode==Mode::Document){
  if(zoom>1)std::snprintf(b,sizeof b,"%u / %u   %ux   %u,%u",page+1,doc.pages,zoom,tile_x+1,tile_y+1);
  else std::snprintf(b,sizeof b,"%u / %u   %ux",page+1,doc.pages,zoom);
  auto* meta=label(root,b,83,82,300,&lv_font_montserrat_16,0xA6B0C8);lv_obj_set_height(meta,lv_font_get_line_height(localized(&lv_font_montserrat_16))+2);
  if(ready){picture=lv_image_create(root);lv_image_set_src(picture,&image);uint32_t scale=std::min<uint32_t>(320,248*256/image.header.w);lv_image_set_scale(picture,scale);lv_obj_align(picture,LV_ALIGN_CENTER,0,-6);attach_touch(picture);}
  if(page)button(root,LV_SYMBOL_LEFT,70,360,52,44,0x23252B,1);if(page+1<doc.pages)button(root,LV_SYMBOL_RIGHT,344,360,52,44,0x23252B,2);
  if(doc.pages)button(root,"Zoom",133,360,86,44,0x303B4C,3);if(zoom>1)button(root,"Pan",230,360,86,44,0x303B4C,4);else if(doc.pages)button(root,"Summary",230,360,100,44,0x23252B,6);
 }
 if(mode==Mode::Offline){
  auto* orb=lv_obj_create(root);lv_obj_set_pos(orb,187,133);lv_obj_set_size(orb,92,92);lv_obj_set_style_radius(orb,46,0);lv_obj_set_style_bg_color(orb,rio_theme::color(0x303136),0);lv_obj_set_style_border_width(orb,0,0);lv_obj_remove_flag(orb,LV_OBJ_FLAG_SCROLLABLE);
  auto* glyph=label(orb,LV_SYMBOL_DIRECTORY,0,0,90,rio_ui_fonts::text(42),0xA2D9D1);lv_obj_center(glyph);
  label(root,"Not connected",75,247,316,&lv_font_montserrat_28,0xF6F3F8);
  label(root,"Connect RIO gateway",75,291,316,&lv_font_montserrat_20,0xA5A2AA);
 }else if(status[0])label(root,status,75,mode==Mode::Directory?113:205,316,&lv_font_montserrat_16,0xBBC7E2);
 if(mode==Mode::Document&&doc.pages){button(root,"Back",136,407,100,38,0x303136,0);button(root,"Full",240,407,100,38,0x303B4C,5);}else button(root,"Back",157,398,152,48,0x303136,0);
}
}
