#include "rio_ui_i18n.h"
#include "rio_version.h"
#include "rio_theme.h"
#include "rio_local_music.h"
#include "rio_ui.h"
#include "rio_launcher.h"
#include "rio_launcher_icons.h"
#include "../assets/rio_font_cjk.h"
#include "rio_fitness_ui.h"
#include "rio_app_digits.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <algorithm>
#include <cstdlib>
#include <cmath>
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_42)

namespace {
constexpr uint32_t BG=0x000000, CARD=0x1C1D21, TEXT=0xF6F3F8, MUTED=0xA5A2AA,
                   BLUE=0xADC6F9, ON_BLUE=0x112A4B, YELLOW=0xFFD17D, PINK=0xF59A9E,
                   GREEN=0xAED8B0, PURPLE=0xC9B9EF, TEAL=0xA2D9D1;
constexpr uint32_t enc(RioApp app,unsigned op){ return (uint32_t(app)<<16)|op; }
struct Binding { RioCallbacks cb{}; RioAction action{}; uint32_t value{}; };
struct AppView {
    lv_obj_t* view=nullptr; lv_obj_t* main=nullptr; lv_obj_t* scroll=nullptr;
    lv_obj_t* title=nullptr; lv_obj_t* clock=nullptr; lv_obj_t* primary=nullptr; lv_obj_t* secondary=nullptr;
    lv_obj_t* detail=nullptr; lv_obj_t* action_text=nullptr; lv_obj_t* arc=nullptr;
    lv_obj_t* plus=nullptr; lv_obj_t* minus=nullptr; lv_obj_t* reset=nullptr;
    lv_obj_t* art[10]{}; float sand=1.f;
    lv_obj_t* gallery[6]{}; int gallery_n=0,gallery_group=0; uint8_t gallery_ids[6]{};
    lv_obj_t* zones[3]{}; lv_obj_t* calendar=nullptr; int calendar_day=-1;
    RioCallbacks cb{}; RioDeviceProfile profile=RIO_PROFILE_REFERENCE; RioPage page=RIO_HOME; RioApp app=RIO_APP_ABOUT; Binding binding[40]{}; size_t used=0;
    uint32_t timer_max=0; uint8_t focus=0xff;
    lv_obj_t* notification_cta[8]{};
    lv_obj_t* service_rows[8]{},* service_titles[8]{},* service_bodies[8]{},* service_meta[8]{};
    size_t service_bindings[8]{};lv_obj_t* service_status=nullptr;lv_obj_t* service_end=nullptr;lv_obj_t* service_controls[5]{};
    bool service_layout=false,agenda=false;lv_obj_t* utility[6]{};
};
const lv_font_t* latin_font(unsigned px) {
    switch(px){
    case 16:return &rio_google_sans_16;
    case 18:return &rio_google_sans_18;
    case 20:case 22:return &rio_google_sans_20;
    case 24:case 28:case 32:return &rio_google_sans_bold_26;
    case 40:case 42:case 48:return &rio_google_sans_42;
    default:return &rio_google_sans_20;
    }
}
const lv_font_t* font(unsigned px) {
    static lv_font_t localized[5]{};
    static lv_font_t symbols{};
    static bool ready=false;
    constexpr unsigned sizes[]={16,18,20,26,42};
    if(!ready){
        symbols=*LV_FONT_DEFAULT;
#if LV_FONT_SOURCE_HAN_SANS_SC_16_CJK
        symbols.fallback=&rio_font_cjk;
#endif
        for(int i=0;i<5;++i){localized[i]=*latin_font(sizes[i]);localized[i].fallback=&symbols;}
        ready=true;
    }
    return &localized[px<=16?0:px<=18?1:px<=22?2:px<=32?3:4];
}
void plain(lv_obj_t* o,uint32_t col=BG,lv_opa_t opa=LV_OPA_COVER,int radius=0){
    lv_obj_remove_style_all(o); lv_obj_set_style_bg_color(o,rio_theme::color(col),0);
    lv_obj_set_style_bg_opa(o,opa,0);lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_style_border_width(o,0,0);lv_obj_set_style_pad_all(o,0,0);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
}
lv_obj_t* box(lv_obj_t* p,int x,int y,int w,int h,uint32_t col=BG,int r=0){
    auto* o=lv_obj_create(p);plain(o,col,LV_OPA_COVER,r);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);return o;
}
lv_obj_t* label(lv_obj_t* p,const char* txt,int x,int y,int w,unsigned size,uint32_t col=TEXT,lv_text_align_t align=LV_TEXT_ALIGN_CENTER){
    auto* o=lv_label_create(p);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);
    lv_obj_set_style_text_font(o,font(size),0);lv_obj_set_style_text_color(o,rio_theme::color(col),0);
    lv_obj_set_style_text_align(o,align,0);lv_obj_set_style_text_letter_space(o,0,0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_CLIP);lv_label_set_text(o,rio_ui_i18n::caption(txt?txt:""));return o;
}
void text(lv_obj_t* o,const char* s){
    if(o && std::strcmp(lv_label_get_text(o),s?s:""))lv_label_set_text(o,s?s:"");
}
void click(lv_event_t* e){
    if(lv_event_get_code(e)!=LV_EVENT_CLICKED)return;
    auto* b=static_cast<Binding*>(lv_event_get_user_data(e));if(!b||!b->cb.dispatch)return;
    // Dispatch may synchronously replace and delete this view.
    const Binding copy=*b;copy.cb.dispatch(copy.action,copy.value,copy.cb.ctx);
}
void bind(AppView* a,lv_obj_t* o,RioAction act,uint32_t val=0){
    if(a->used>=sizeof(a->binding)/sizeof(a->binding[0]))return;
    auto& b=a->binding[a->used++];b={a->cb,act,val};
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(o,click,LV_EVENT_CLICKED,&b);
}
struct Btn{lv_obj_t* o;lv_obj_t* t;};
Btn button(AppView* a,lv_obj_t* p,const char* name,int x,int y,int w,int h,RioAction act,uint32_t v=0,bool primary=false){
    auto* o=lv_button_create(p);plain(o,primary?BLUE:CARD,LV_OPA_COVER,h/2);
    lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_color(o,rio_theme::color(primary?0x90ABE3:0x414249),LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o,rio_theme::color(0x23252B),LV_STATE_DISABLED);lv_obj_add_flag(o,LV_OBJ_FLAG_STATE_TRICKLE);
    auto* t=lv_label_create(o);lv_obj_set_style_text_font(t,font(24),0);lv_obj_set_style_text_color(t,rio_theme::color(primary?ON_BLUE:TEXT),0);
    lv_obj_set_style_text_color(t,rio_theme::color(0x777D88),LV_STATE_DISABLED);lv_label_set_text(t,rio_ui_i18n::caption(name));lv_obj_center(t);lv_obj_remove_flag(t,LV_OBJ_FLAG_CLICKABLE);bind(a,o,act,v);return {o,t};
}
Btn app_btn(AppView* a,const char* name,int x,int y,int w,int h,unsigned op,bool primary=false){
    return button(a,a->main,name,x,y,w,h,RIO_ACT_APP_ACTION,enc(a->app,op),primary);
}
void hcenter(lv_obj_t* o){lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);}
void header(AppView* a,const RioModel* m,const char* name){
    a->clock=label(a->main,m->time[0]?m->time:"--:--",153,9,160,20,MUTED);
    if(m->demo)label(a->main,"DEMO",188,33,90,16,MUTED);
    a->title=label(a->main,name,100,62,266,std::strlen(name)>12?24:28,TEXT);
    // A deliberate, comfortably inset navigation affordance. Native circular clipping respects its location.
    button(a,a->main,LV_SYMBOL_LEFT,62,65,54,54,RIO_ACT_BACK);
}
void numeral(lv_obj_t* o,const char* value){
    if(!o)return;
    const lv_font_t* target=font(48);
    if(lv_obj_get_style_text_font(o,LV_PART_MAIN)!=target)lv_obj_set_style_text_font(o,target,0);
    text(o,value);
}
void digits(AppView* a,const char* value,int y=143,uint32_t col=TEXT){
    a->primary=label(a->main,value,70,y,326,48,col);
    numeral(a->primary,value);
}
struct Item{RioApp app;const char* name;const char* hint;const char* icon;uint32_t color;};
const Item items[]={
 {RIO_APP_CLOCK,"Clock","time and date",LV_SYMBOL_REFRESH,BLUE},
 {RIO_APP_MUSIC,"Music","phone playback",LV_SYMBOL_AUDIO,PINK},
 {RIO_APP_CALENDAR,"Calendar","month and date",LV_SYMBOL_LIST,BLUE},
 {RIO_APP_WEATHER,"Weather","connect a provider",LV_SYMBOL_TINT,TEAL},
 {RIO_APP_ALARM,"Alarm","daily local time",LV_SYMBOL_BELL,YELLOW},
 {RIO_APP_TIMER,"Timer","countdown",LV_SYMBOL_REFRESH,YELLOW},
 {RIO_APP_STOPWATCH,"Stopwatch","elapsed time",LV_SYMBOL_PLAY,BLUE},
 {RIO_APP_SETTINGS,"Settings","sound and preferences",LV_SYMBOL_SETTINGS,YELLOW},
 {RIO_APP_BATTERY,"Battery","power status",LV_SYMBOL_BATTERY_FULL,GREEN},
 {RIO_APP_WORLD_CLOCK,"World clock","UTC and local times",LV_SYMBOL_GPS,PURPLE},
 {RIO_APP_NOTIFICATIONS,"Notifications","pair your phone",LV_SYMBOL_ENVELOPE,BLUE},
 {RIO_APP_LEVEL,"Level","sensor required",LV_SYMBOL_MINUS,GREEN},
 {RIO_APP_NOISE,"Noise","sensor required",LV_SYMBOL_VOLUME_MAX,PINK},
 {RIO_APP_CAMERA,"Camera","phone remote",LV_SYMBOL_IMAGE,PURPLE},
 {RIO_APP_ABOUT,"About","RiOS watch",LV_SYMBOL_LIST,TEAL},
 {RIO_APP_CALCULATOR,"Calculator","local arithmetic",LV_SYMBOL_PLUS,PURPLE},
 {RIO_APP_FLASHLIGHT,"Flashlight","white screen light",LV_SYMBOL_TINT,YELLOW},
 {RIO_APP_CONTROLS,"Quick controls","display and sound",LV_SYMBOL_SETTINGS,BLUE},
 {RIO_APP_HEALTH,"Health","sensor data",LV_SYMBOL_PLUS,GREEN},
 {RIO_APP_FILES,"Files","resource explorer",LV_SYMBOL_DIRECTORY,TEAL},
 {RIO_APP_WORKOUT,"Workout","GPS or indoor session",LV_SYMBOL_PLAY,GREEN},
 {RIO_APP_HEALTH_HISTORY,"Health history","local sensor records",LV_SYMBOL_LIST,TEAL},
 {RIO_APP_MINI_APPS,"Mini apps","owner signed",LV_SYMBOL_LIST,TEAL},
 {RIO_APP_PHONE,"Phone","paired call controls",LV_SYMBOL_CALL,GREEN},
 {RIO_APP_LOCAL_MUSIC,"On watch","local playlist",LV_SYMBOL_AUDIO,PINK},
 {RIO_APP_CONNECTORS,"Connectors","owner-approved services",LV_SYMBOL_LIST,TEAL},
 {RIO_APP_SKILLS,"Skills","owner-selected guidance",LV_SYMBOL_LIST,PURPLE},
 {RIO_APP_AUTOMATIONS,"Automations","schedules & hooks",LV_SYMBOL_REFRESH,TEAL}
};
const Item* item_for(RioApp id){for(const auto& i:items)if(i.app==id)return &i;return nullptr;}
void gallery_focus(AppView* a,uint8_t id){
    if(a->focus==id)return;
    a->focus=id;
    for(int i=0;i<a->gallery_n;i++){
        const bool active=id==a->gallery_ids[i];
        lv_obj_set_style_border_width(a->gallery[i],active?2:0,0);
        lv_obj_set_style_border_color(a->gallery[i],rio_theme::color(BLUE),0);
    }
}
void gallery_swipe(lv_event_t* e){
    auto* a=static_cast<AppView*>(lv_event_get_user_data(e));auto* indev=lv_indev_active();
    if(!a||!indev||!a->cb.dispatch)return;
    const auto& catalog=rio_launcher::catalog(a->profile,rio_local_view().count>0);auto direction=lv_indev_get_gesture_dir(indev);int next=a->gallery_group;
    if(direction==LV_DIR_LEFT)++next;else if(direction==LV_DIR_RIGHT)--next;else return;
    if(next>=0&&next<catalog.groups){lv_indev_wait_release(indev);a->cb.dispatch(RIO_ACT_GALLERY_FOCUS,catalog.order[catalog.starts[next]],a->cb.ctx);}
}
void gallery(AppView* a,const RioModel* m){
    const auto& catalog=rio_launcher::catalog(m->device_profile,rio_local_view().count>0);a->profile=m->device_profile;
    a->gallery_group=catalog.group(m->app_focus);
    a->clock=label(a->main,m->time[0]?m->time:"--:--",153,10,160,20,MUTED);
    if(m->demo)label(a->main,"DEMO",188,34,90,16,MUTED);
    a->title=label(a->main,catalog.names[a->gallery_group],125,62,266,28,TEXT);
    button(a,a->main,LV_SYMBOL_HOME,62,65,54,54,RIO_ACT_HOME);
    lv_obj_add_flag(a->main,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->main,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->main,gallery_swipe,LV_EVENT_GESTURE,a);
    const int first=catalog.starts[a->gallery_group],end=catalog.starts[a->gallery_group+1];
    for(int i=first;i<end;++i){
        const Item* item=item_for(catalog.order[i]);if(!item)continue;
        const int slot=a->gallery_n++,row=slot/2,col=slot%2;
        const bool lone=i==end-1&&(end-first)%2;
        int x=lone?151:64+col*176,y=124+row*90;
        // A four-app page balances the two rows around the center.
        const bool spacious=end-first==4;if(spacious)y=137+row*113;
        auto* card=lv_button_create(a->main);plain(card,CARD,LV_OPA_COVER,26);
        lv_obj_set_size(card,162,spacious?104:82);lv_obj_set_pos(card,x,y);
        lv_obj_set_style_bg_color(card,rio_theme::color(0x42434A),LV_STATE_PRESSED);
        if(m->device_profile==RIO_PROFILE_WAVESHARE_146){
            lv_obj_set_style_border_width(card,1,0);lv_obj_set_style_border_color(card,rio_theme::color(0x303238),0);
            bool remote=item->app==RIO_APP_PHONE||item->app==RIO_APP_MUSIC||item->app==RIO_APP_CAMERA||item->app==RIO_APP_WEATHER||
                item->app==RIO_APP_CONNECTORS||item->app==RIO_APP_SKILLS||item->app==RIO_APP_AUTOMATIONS||item->app==RIO_APP_FILES||item->app==RIO_APP_NOTIFICATIONS;
            auto* dot=box(card,139,12,7,7,remote?0xADC6F9:0xA2D9D1,4);lv_obj_remove_flag(dot,LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_add_flag(card,LV_OBJ_FLAG_GESTURE_BUBBLE);
        auto* icon=box(card,60,spacious?15:6,42,42,item->color,21);
        lv_obj_add_event_cb(icon,rio_launcher::draw_icon,LV_EVENT_DRAW_MAIN,(void*)(uintptr_t)item->app);
        lv_obj_remove_flag(icon,LV_OBJ_FLAG_CLICKABLE);
        auto* title=label(card,item->name,4,spacious?66:52,154,std::strlen(item->name)>11?18:20,TEXT);
        lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);
        lv_obj_remove_flag(title,LV_OBJ_FLAG_CLICKABLE);
        a->gallery[slot]=card;a->gallery_ids[slot]=item->app;
        bind(a,card,RIO_ACT_DETAIL,(uint32_t)item->app);
    }
    char page[24];std::snprintf(page,sizeof page,"%d / %d",a->gallery_group+1,catalog.groups);
    label(a->main,page,194,413,78,18,MUTED);
    const int prev=a->gallery_group-1,next=a->gallery_group+1;
    auto p=button(a,a->main,LV_SYMBOL_LEFT,137,398,54,46,RIO_ACT_GALLERY_FOCUS,prev>=0?catalog.order[catalog.starts[prev]]:0);
    auto n=button(a,a->main,LV_SYMBOL_RIGHT,275,398,54,46,RIO_ACT_GALLERY_FOCUS,next<catalog.groups?catalog.order[catalog.starts[next]]:0);
    if(prev<0)lv_obj_add_state(p.o,LV_STATE_DISABLED);
    if(next>=catalog.groups)lv_obj_add_state(n.o,LV_STATE_DISABLED);
}
bool valid_time(const RioModel* m,std::time_t& now,std::tm& local){
    if(!m->civil_time_valid)return false;
    now=std::time_t(m->utc_seconds);
    const std::time_t stamp=std::time_t(m->utc_seconds+int64_t(m->utc_offset_minutes)*60);
    auto* t=std::gmtime(&stamp);
    if(!t)return false;local=*t;return true;
}
// Numeric timestamps on the HTTP/MCU wire are UTC seconds. Preserve
// already-formatted legacy labels; never invent a local offset when unknown.
const char* notice_time(const RioModel* m,const char* raw,char* out,size_t cap){
    constexpr const char* missing="Arrival time unavailable";
    if(!raw||!*raw)return missing;
    for(const char* p=raw;*p;++p)if(*p<'0'||*p>'9')return raw;
    constexpr uint64_t max_utc=4102444799ULL;
    uint64_t utc=0;
    for(const char* p=raw;*p;++p){unsigned d=unsigned(*p-'0');if(utc>(max_utc-d)/10)return missing;utc=utc*10+d;}
    if(utc<1577836800ULL)return missing;
    const int64_t local=int64_t(utc)+(m->civil_time_valid?int64_t(m->utc_offset_minutes)*60:0);
    const std::time_t stamp=std::time_t(local);
    if(int64_t(stamp)!=local)return missing;
    const auto* t=std::gmtime(&stamp);if(!t)return missing;
    std::snprintf(out,cap,"%02d-%02d %02d:%02d%s",t->tm_mon+1,t->tm_mday,t->tm_hour,t->tm_min,m->civil_time_valid?"":" UTC");
    return out;
}
void show_pair(AppView* a,const char* icon,const char* title,const char* explain,const char* footer){
    auto* orb=box(a->main,187,132,92,92,CARD,46);
    auto* symbol=lv_label_create(orb);lv_obj_set_style_text_font(symbol,font(40),0);lv_obj_set_style_text_color(symbol,rio_theme::color(BLUE),0);lv_label_set_text(symbol,icon);lv_obj_center(symbol);
    a->primary=label(a->main,title,58,247,350,28,TEXT);
    a->secondary=label(a->main,explain,65,289,336,20,MUTED);lv_label_set_long_mode(a->secondary,LV_LABEL_LONG_WRAP);
    a->detail=label(a->main,footer,88,368,290,16,MUTED);lv_label_set_long_mode(a->detail,LV_LABEL_LONG_WRAP);
}
void level_ring(AppView* a,uint32_t col,int value,int maximum){
    a->arc=lv_arc_create(a->main);lv_obj_set_pos(a->arc,7,7);lv_obj_set_size(a->arc,452,452);
    lv_arc_set_rotation(a->arc,270);lv_arc_set_bg_angles(a->arc,18,342);lv_arc_set_range(a->arc,0,std::max(maximum,1));
    lv_arc_set_value(a->arc,std::clamp(value,0,std::max(maximum,1)));
    lv_obj_set_style_arc_color(a->arc,rio_theme::color(0x27292E),LV_PART_MAIN);lv_obj_set_style_arc_width(a->arc,7,LV_PART_MAIN);
    lv_obj_set_style_arc_color(a->arc,rio_theme::color(col),LV_PART_INDICATOR);lv_obj_set_style_arc_width(a->arc,7,LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(a->arc,LV_OPA_TRANSP,LV_PART_KNOB);lv_obj_set_style_pad_all(a->arc,0,LV_PART_KNOB);
    lv_obj_remove_flag(a->arc,LV_OBJ_FLAG_CLICKABLE);lv_obj_move_background(a->arc);
}
// The arcs and instruments are native LVGL objects, not flattened screenshots.
lv_obj_t* dial(lv_obj_t* p,int diameter,int width,uint32_t color,int start=0,int end=360,bool progress=false){
    auto* o=lv_arc_create(p);lv_obj_remove_style_all(o);lv_obj_set_size(o,diameter,diameter);
    lv_obj_align(o,LV_ALIGN_CENTER,0,0);lv_arc_set_rotation(o,270);
    lv_arc_set_bg_angles(o,start,end);lv_arc_set_range(o,0,100);lv_arc_set_value(o,0);
    lv_obj_set_style_arc_color(o,rio_theme::color(progress?0x202126:color),LV_PART_MAIN);
    lv_obj_set_style_arc_width(o,width,LV_PART_MAIN);lv_obj_set_style_arc_rounded(o,true,LV_PART_MAIN);
    lv_obj_set_style_arc_color(o,rio_theme::color(color),LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(o,progress?width:0,LV_PART_INDICATOR);lv_obj_set_style_arc_rounded(o,true,LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,LV_PART_KNOB);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);lv_obj_move_background(o);return o;
}
lv_obj_t* stroke(lv_obj_t* p,const lv_point_precise_t* points,size_t n,uint32_t col,int width=2){
    auto* line=lv_line_create(p);lv_line_set_points(line,points,n);lv_obj_set_pos(line,0,0);
    lv_obj_set_style_line_color(line,rio_theme::color(col),0);lv_obj_set_style_line_width(line,width,0);
    lv_obj_set_style_line_rounded(line,true,0);lv_obj_remove_flag(line,LV_OBJ_FLAG_CLICKABLE);return line;
}
void disk(lv_obj_t* p,int x,int y,int d){
    box(p,x,y,d,d,0x131419,d/2);
    for(int i=1;i<7&&d-i*12>8;i++){const int size=d-i*12;auto* o=box(p,x+i*6,y+i*6,size,size,0x15161A,size/2);
      lv_obj_set_style_border_width(o,1,0);lv_obj_set_style_border_color(o,rio_theme::color(0x23242A),0);}
    auto* core=box(p,x+d/2-22,y+d/2-22,44,44,PINK,22);
    lv_obj_set_style_bg_grad_color(core,rio_theme::color(PURPLE),0);lv_obj_set_style_bg_grad_dir(core,LV_GRAD_DIR_VER,0);
    box(p,x+d/2-3,y+d/2-3,6,6,BG,3);
}
void sand_draw(lv_event_t* e){
    auto* a=static_cast<AppView*>(lv_event_get_user_data(e));auto* layer=lv_event_get_layer(e);
    lv_area_t area{};lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_target(e)),&area);
    auto triangle=[&](int x1,int y1,int x2,int y2,int x3,int y3){
        lv_draw_triangle_dsc_t d;lv_draw_triangle_dsc_init(&d);d.color=rio_theme::color(YELLOW);d.opa=LV_OPA_COVER;
        d.p[0]={area.x1+x1,area.y1+y1};d.p[1]={area.x1+x2,area.y1+y2};d.p[2]={area.x1+x3,area.y1+y3};
        lv_draw_triangle(layer,&d);
    };
    const float f=std::sqrt(std::clamp(a->sand,0.f,1.f));const int w=int(34*f),top=52-int(47*f),lower=58+int(40*f);
    if(w>0)triangle(53-w,top,53+w,top,53,52);
    if(lower<98){triangle(19,98,87,98,53+w,lower);triangle(19,98,53+w,lower,53-w,lower);}
}
void timer_glass(AppView* a){
    static const lv_point_precise_t outline[]={{193,116},{273,116},{236,168},{236,174},{273,217},{193,217},{230,174},{230,168},{193,116}};
    stroke(a->main,outline,9,0x57565A);
    a->art[0]=box(a->main,180,111,106,108,BG);
    lv_obj_set_style_bg_opa(a->art[0],LV_OPA_TRANSP,0);
    lv_obj_remove_flag(a->art[0],LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->art[0],sand_draw,LV_EVENT_DRAW_MAIN,a);
    static const lv_point_precise_t stream[]={{233,163},{233,204}};
    a->art[1]=stroke(a->main,stream,2,YELLOW,2);
}
const char* app_name(RioApp app){for(auto& i:items)if(i.app==app)return i.name;return "Apps";}
void data_scroll(AppView*a,int y,int h){
 a->scroll=box(a->main,40,y,386,h,BG);
 // A rectangular scroll viewport is not a new opaque screen. Its cards
 // paint their own surfaces; transparent empty space preserves circular
 // watch rings and prevents rectangular edge gouges on the round panel.
 lv_obj_set_style_bg_opa(a->scroll,LV_OPA_TRANSP,0);lv_obj_add_flag(a->scroll,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(a->scroll,LV_OBJ_FLAG_SCROLL_MOMENTUM);
 lv_obj_set_scroll_dir(a->scroll,LV_DIR_VER);lv_obj_set_scrollbar_mode(a->scroll,LV_SCROLLBAR_MODE_ACTIVE);
}
void data_rows(AppView*a,bool music){
 int h=music?65:179;
 for(unsigned i=0;i<8;++i){
   auto* row=lv_button_create(a->scroll);plain(row,CARD,LV_OPA_COVER,22);lv_obj_set_size(row,366,h);lv_obj_set_pos(row,10,int(i)*(h+8));
   a->service_rows[i]=row;
   a->service_titles[i]=label(row,"",18,8,330,20,TEXT,LV_TEXT_ALIGN_LEFT);
   // LV_LABEL_LONG_DOT only bounds text if the label has an explicit height.
   // Reserve two title/body lines in notification cards without moving the
   // Mark read target; compact music rows retain one line per field.
   lv_obj_set_style_text_line_space(a->service_titles[i],0,0);
   lv_obj_set_height(a->service_titles[i],music?22:44);
   lv_label_set_long_mode(a->service_titles[i],LV_LABEL_LONG_DOT);
   a->service_bodies[i]=label(row,"",18,music?36:54,330,music?16:18,MUTED,LV_TEXT_ALIGN_LEFT);
   lv_obj_set_style_text_line_space(a->service_bodies[i],0,0);
   lv_obj_set_height(a->service_bodies[i],music?18:42);
   lv_label_set_long_mode(a->service_bodies[i],LV_LABEL_LONG_DOT);
   if(!music){
      lv_obj_remove_flag(row,LV_OBJ_FLAG_CLICKABLE);
      a->service_meta[i]=label(row,"",18,97,330,16,MUTED,LV_TEXT_ALIGN_LEFT);
      lv_obj_set_style_text_line_space(a->service_meta[i],0,0);
      lv_obj_set_height(a->service_meta[i],36);
      lv_label_set_long_mode(a->service_meta[i],LV_LABEL_LONG_DOT);
      a->service_bindings[i]=a->used;
      auto read=button(a,row,"Mark read",199,134,148,38,RIO_ACT_NOTIFICATION_READ,0,true);
      lv_obj_set_style_text_font(read.t,font(18),0);
      a->notification_cta[i]=read.o;
   }else{a->service_bindings[i]=a->used;bind(a,row,RIO_ACT_TRACK_SELECT,0);}
   lv_obj_add_flag(row,LV_OBJ_FLAG_HIDDEN);
 }
 a->service_end=box(a->scroll,193,1,1,1,BG);lv_obj_remove_flag(a->service_end,LV_OBJ_FLAG_CLICKABLE);
}
void show_row(AppView*a,unsigned i,bool visible,uint32_t id,bool clickable){
 auto*r=a->service_rows[i];if(!r)return;
 if(!visible){lv_obj_add_flag(r,LV_OBJ_FLAG_HIDDEN);a->binding[a->service_bindings[i]].value=0;return;}
 lv_obj_remove_flag(r,LV_OBJ_FLAG_HIDDEN);
 auto* target=a->notification_cta[i]?a->notification_cta[i]:r;
 if(clickable)lv_obj_remove_state(target,LV_STATE_DISABLED);else lv_obj_add_state(target,LV_STATE_DISABLED);
 a->binding[a->service_bindings[i]].value=id;
}
bool available(RioServiceNumber x){return x.status==RIO_DATA_AVAILABLE;}
bool current_or_stale(RioServiceNumber x){return x.status==RIO_DATA_AVAILABLE||x.status==RIO_DATA_STALE;}
void control_enabled(lv_obj_t*o,bool enabled){if(!o)return;if(enabled)lv_obj_remove_state(o,LV_STATE_DISABLED);else lv_obj_add_state(o,LV_STATE_DISABLED);}
void detail(AppView* a,const RioModel* m){
    header(a,m,app_name(a->app));
    switch(a->app){
    case RIO_APP_CLOCK:
        digits(a,m->time,165,BLUE);a->secondary=label(a->main,m->date,68,254,330,24,TEXT);
        button(a,a->main,"RiOS",137,332,192,65,RIO_ACT_HOME,0,true);break;
    case RIO_APP_TIMER:
        a->timer_max=std::max<unsigned>(m->timer_seconds,1);level_ring(a,YELLOW,m->timer_seconds,a->timer_max);
        timer_glass(a);digits(a,"00:00",225);
        a->secondary=label(a->main,"Set countdown",76,270,314,16,MUTED);
        lv_obj_set_y(a->secondary,274);
        a->minus=app_btn(a,"-1m",105,293,112,42,4).o;
        a->plus=app_btn(a,"+1m",249,293,112,42,3).o;
        a->action_text=app_btn(a,"Start",89,346,136,62,1,true).t;
        a->reset=app_btn(a,"Reset",241,346,136,62,2).o;
        break;
    case RIO_APP_STOPWATCH:
        for(int i=0;i<4;i++)a->art[i]=dial(a->main,444-i*22,6,i==0?GREEN:i==1?BLUE:i==2?PINK:PURPLE,8,352,true);
        digits(a,"00:00",156);a->secondary=label(a->main,"Elapsed time",68,250,330,20,MUTED);
        a->action_text=app_btn(a,"Start",89,340,136,64,1,true).t;
        a->reset=app_btn(a,"Reset",241,340,136,64,2).o;break;
    case RIO_APP_ALARM:
        {auto* sky=box(a->main,0,0,466,466,0x070B1D,233);lv_obj_set_style_bg_grad_color(sky,rio_theme::color(0x59405F),0);lv_obj_set_style_bg_grad_dir(sky,LV_GRAD_DIR_VER,0);lv_obj_set_style_bg_main_stop(sky,20,0);lv_obj_set_style_bg_grad_stop(sky,192,0);lv_obj_move_background(sky);
        auto* sun=box(a->main,196,219,74,74,YELLOW,37);lv_obj_set_style_shadow_color(sun,rio_theme::color(YELLOW),0);lv_obj_set_style_shadow_width(sun,28,0);lv_obj_set_style_shadow_opa(sun,LV_OPA_50,0);lv_obj_move_background(sun);lv_obj_move_background(sky);
        auto* horizon=box(a->main,-50,269,566,300,0x07090D,140);lv_obj_move_background(horizon);lv_obj_move_background(sun);lv_obj_move_background(sky);}
        digits(a,"07:00",145);a->secondary=label(a->main,"Every day",68,197,330,20,MUTED);
        a->minus=app_btn(a,"-5m",103,280,118,58,4).o;
        a->plus=app_btn(a,"+5m",245,280,118,58,3).o;
        a->action_text=app_btn(a,"Enable",129,348,208,62,1,true).t;break;
    case RIO_APP_MUSIC:
        if(!m->demo){
          a->service_layout=true;
          a->art[0]=dial(a->main,446,5,PINK,8,352,true);disk(a->main,94,110,78);
          a->primary=label(a->main,"No track",185,110,205,24,TEXT,LV_TEXT_ALIGN_LEFT);lv_label_set_long_mode(a->primary,LV_LABEL_LONG_DOT);
          a->secondary=label(a->main,"Pair your phone",185,140,205,18,MUTED,LV_TEXT_ALIGN_LEFT);lv_label_set_long_mode(a->secondary,LV_LABEL_LONG_DOT);
          a->detail=label(a->main,"",185,164,205,16,MUTED,LV_TEXT_ALIGN_LEFT);
          a->service_controls[0]=button(a,a->main,LV_SYMBOL_PREV,72,201,80,61,RIO_ACT_TRACK_PREV).o;
          auto play=button(a,a->main,LV_SYMBOL_PLAY,183,196,100,70,RIO_ACT_PLAY_PAUSE,0,true);a->service_controls[1]=play.o;a->action_text=play.t;
          a->service_controls[2]=button(a,a->main,LV_SYMBOL_NEXT,314,201,80,61,RIO_ACT_TRACK_NEXT).o;
          a->service_controls[3]=button(a,a->main,LV_SYMBOL_MINUS,108,270,61,45,RIO_ACT_VOLUME_DOWN).o;
          a->service_controls[4]=button(a,a->main,LV_SYMBOL_PLUS,297,270,61,45,RIO_ACT_VOLUME_UP).o;
          a->service_status=label(a->main,"",173,280,120,16,MUTED);
          data_scroll(a,325,111);data_rows(a,true);break;
        }
        disk(a->main,184,111,98);
        a->primary=label(a->main,"No track",66,207,334,24);lv_label_set_long_mode(a->primary,LV_LABEL_LONG_DOT);
        a->secondary=label(a->main,"Pair your phone",70,246,326,20,MUTED);lv_label_set_long_mode(a->secondary,LV_LABEL_LONG_DOT);
        button(a,a->main,LV_SYMBOL_PREV,82,292,82,70,RIO_ACT_TRACK_PREV);
        a->action_text=button(a,a->main,LV_SYMBOL_PLAY,191,288,84,78,RIO_ACT_PLAY_PAUSE,0,true).t;
        button(a,a->main,LV_SYMBOL_NEXT,302,292,82,70,RIO_ACT_TRACK_NEXT);
        button(a,a->main,LV_SYMBOL_MINUS,159,375,58,54,RIO_ACT_VOLUME_DOWN);button(a,a->main,LV_SYMBOL_PLUS,249,375,58,54,RIO_ACT_VOLUME_UP);
        break;
    case RIO_APP_SETTINGS:
        app_btn(a,"Black",68,119,158,54,2,!rio_theme::light());
        app_btn(a,"White",240,119,158,54,3,rio_theme::light());
        label(a->main,"Button color",83,190,300,18,MUTED);
        for(unsigned i=0;i<6;i++){
            auto sw=app_btn(a,i==rio_theme::accent()?LV_SYMBOL_OK:"",58+60*i,224,50,50,10+i);
            lv_obj_set_style_bg_color(sw.o,lv_color_hex(rio_theme::light()?rio_theme::daytime[i]:rio_theme::swatches[i]),0);
            lv_obj_set_style_text_color(sw.t,lv_color_hex(rio_theme::light()?0xFFFFFF:0x112A4B),0);
        }
        button(a,a->main,LV_SYMBOL_MINUS,85,299,68,52,RIO_ACT_VOLUME_DOWN);
        a->secondary=label(a->main,"",154,312,158,20,TEXT);
        button(a,a->main,LV_SYMBOL_PLUS,313,299,68,52,RIO_ACT_VOLUME_UP);
        a->action_text=app_btn(a,"Mute",143,363,180,52,1).t;
        break;
    case RIO_APP_WORKOUT:case RIO_APP_HEALTH_HISTORY:a->utility[5]=rio_fitness_view_create(a->main,m,a->cb,a->app==RIO_APP_WORKOUT);break;
    case RIO_APP_CALCULATOR:{
        a->primary=label(a->main,"0",70,99,246,42,BLUE,LV_TEXT_ALIGN_RIGHT);
        app_btn(a,"C",322,105,66,43,RIO_CALC_CLEAR);
        const char* keys[16]={"7","8","9","/","4","5","6","x","1","2","3","-",".","0","=","+"};
        const unsigned ops[16]={7,8,9,RIO_CALC_DIV,4,5,6,RIO_CALC_MUL,1,2,3,RIO_CALC_SUB,RIO_CALC_DOT,0,RIO_CALC_EQ,RIO_CALC_ADD};
        for(int i=0;i<16;i++){auto b=app_btn(a,keys[i],78+(i%4)*78,161+(i/4)*58,52,52,ops[i],false);if(i%4==3||ops[i]==RIO_CALC_EQ){lv_obj_set_style_bg_color(b.o,rio_theme::color(0xC67C22),0);lv_obj_set_style_text_color(b.t,rio_theme::color(TEXT),0);}}
        break;}
    case RIO_APP_FLASHLIGHT:
        a->utility[0]=box(a->main,55,124,356,223,CARD,70);
        a->primary=label(a->utility[0],"Screen light",15,91,326,28,BLUE);
        a->action_text=app_btn(a,"On",139,354,188,58,1,true).t;
        break;
    case RIO_APP_CONTROLS:
        a->secondary=label(a->main,"Brightness",83,122,300,24,MUTED);
        a->utility[0]=app_btn(a,LV_SYMBOL_MINUS,79,165,76,55,4).o;
        a->primary=label(a->main,"--%",157,176,152,32,BLUE);
        a->utility[1]=app_btn(a,LV_SYMBOL_PLUS,311,165,76,55,3).o;
        a->utility[2]=app_btn(a,"Sound",76,235,154,64,1,true).t;
        a->utility[3]=app_btn(a,"DND",236,235,154,64,2).t;
        a->service_status=label(a->main,"",76,317,314,20,MUTED);
        a->detail=label(a->main,"",75,355,316,16,MUTED);
        break;
    case RIO_APP_HEALTH:{
        dial(a->main,444,3,PINK,8,352);
        static const lv_point_precise_t heart[]={{233,146},{220,134},{214,125},{215,117},{222,112},{231,117},{233,120},{238,114},{246,112},{253,117},{254,126},{247,136},{233,146}};
        stroke(a->main,heart,13,PINK,3);
        a->utility[0]=label(a->main,"--",78,156,310,42,PINK);
        label(a->main,"Heart rate · BPM",75,206,316,18,MUTED);
        const char* names[]={"SpO2 (%)","Steps today"};
        for(int i=0;i<2;i++){const int x=73+i*164;
          box(a->main,x,256,156,79,CARD,25);
          label(a->main,names[i],x,266,156,16,MUTED);
          a->utility[i+1]=label(a->main,"--",x,288,156,28,TEXT);
        }
        a->detail=label(a->main,"Requires actual sensors",62,371,342,16,MUTED);
        break;}
    case RIO_APP_BATTERY:
        level_ring(a,GREEN,m->battery,100);lv_obj_set_style_arc_width(a->arc,11,LV_PART_MAIN);lv_obj_set_style_arc_width(a->arc,11,LV_PART_INDICATOR);lv_obj_set_style_arc_rounded(a->arc,true,LV_PART_INDICATOR);
        digits(a,"--%",160,GREEN);
        a->secondary=label(a->main,"Power status",63,260,340,20,MUTED);
        a->detail=label(a->main,"",63,295,340,16,MUTED);
        break;
    case RIO_APP_CALENDAR:{
        a->agenda=m->calendar_agenda;
        a->art[0]=dial(a->main,444,5,BLUE,10,350,true);
        for(int i=0;i<RIO_MAX_EVENTS&&i<8;i++){a->art[i+1]=dial(a->main,424,5,(i%3==0)?TEAL:(i%3==1)?PURPLE:YELLOW,0,1);lv_obj_add_flag(a->art[i+1],LV_OBJ_FLAG_HIDDEN);}
        if(a->agenda){
          a->service_status=label(a->main,"Agenda",70,120,326,20,MUTED);
          data_scroll(a,153,214);
          for(int i=0;i<RIO_MAX_EVENTS;i++){
            auto* row=box(a->scroll,10,i*69,366,63,CARD,20);a->service_rows[i]=row;
            a->service_titles[i]=label(row,"",14,8,338,20,TEXT,LV_TEXT_ALIGN_LEFT);
            a->service_bodies[i]=label(row,"",14,35,338,16,MUTED,LV_TEXT_ALIGN_LEFT);
            lv_label_set_long_mode(a->service_titles[i],LV_LABEL_LONG_DOT);lv_obj_add_flag(row,LV_OBJ_FLAG_HIDDEN);
          }
          app_btn(a,"Month",136,371,194,52,1,true);break;
        }
        std::time_t now{};std::tm t{};
#if LV_USE_CALENDAR
        if(valid_time(m,now,t)){
            a->calendar=lv_calendar_create(a->main);lv_obj_set_pos(a->calendar,64,119);lv_obj_set_size(a->calendar,338,258);
            a->calendar_day=(t.tm_year+1900)*10000+(t.tm_mon+1)*100+t.tm_mday;lv_calendar_set_today_date(a->calendar,t.tm_year+1900,t.tm_mon+1,t.tm_mday);lv_calendar_set_month_shown(a->calendar,t.tm_year+1900,t.tm_mon+1);
            lv_obj_set_style_bg_color(a->calendar,rio_theme::color(CARD),0);lv_obj_set_style_bg_opa(a->calendar,LV_OPA_COVER,0);
            lv_obj_set_style_radius(a->calendar,22,0);lv_obj_set_style_border_width(a->calendar,0,0);
            lv_obj_set_style_text_font(a->calendar,font(16),0);lv_obj_set_style_text_color(a->calendar,rio_theme::color(TEXT),0);
#if LV_USE_CALENDAR_HEADER_ARROW
            lv_calendar_add_header_arrow(a->calendar);
#endif
            auto* bm=lv_calendar_get_btnmatrix(a->calendar);
            lv_obj_set_style_bg_color(bm,rio_theme::color(CARD),LV_PART_MAIN);
            lv_obj_set_style_text_color(bm,rio_theme::color(TEXT),LV_PART_ITEMS);
            lv_obj_set_style_text_font(bm,font(18),LV_PART_ITEMS);
            lv_obj_set_style_border_width(bm,0,LV_PART_ITEMS);lv_obj_set_style_radius(bm,8,LV_PART_ITEMS);
            app_btn(a,"Agenda",139,384,188,50,1,true);
        }else
#endif
        {a->primary=label(a->main,m->date,70,172,326,32);a->secondary=label(a->main,"Sync calendar time",65,250,336,20,MUTED);app_btn(a,"Agenda",139,384,188,50,1,true);}
        break;}
    case RIO_APP_WORLD_CLOCK:{
        dial(a->main,444,12,0x26324C,0,179);dial(a->main,444,12,0x48402A,181,359);
        const char* names[]={"UTC","Beijing  +8","Tokyo  +9"};
        for(int i=0;i<3;i++){
            auto* row=box(a->main,42,124+i*91,382,81,CARD,41);
            label(row,names[i],22,25,186,20,TEXT,LV_TEXT_ALIGN_LEFT);
            a->zones[i]=label(row,"--:--",192,23,158,28,BLUE,LV_TEXT_ALIGN_RIGHT);
        }break;}
    case RIO_APP_WEATHER:
        dial(a->main,418,2,0x514827,58,302);
        digits(a,"--",137,TEAL);a->secondary=label(a->main,"No weather data",57,242,352,24,TEXT);
        a->detail=label(a->main,"Connect a provider",60,283,346,20,MUTED);lv_label_set_long_mode(a->detail,LV_LABEL_LONG_WRAP);
        a->service_status=label(a->main,"",72,329,322,16,MUTED);a->utility[0]=app_btn(a,"Refresh",143,363,180,49,1,true).o;break;
    case RIO_APP_NOTIFICATIONS:
        a->service_status=label(a->main,"",70,119,326,20,MUTED);
        data_scroll(a,153,284);data_rows(a,false);
        a->utility[0]=box(a->main,187,159,92,92,CARD,46);
        {auto* icon=lv_label_create(a->utility[0]);lv_obj_set_style_text_font(icon,font(40),0);lv_obj_set_style_text_color(icon,rio_theme::color(BLUE),0);lv_label_set_text(icon,LV_SYMBOL_ENVELOPE);lv_obj_center(icon);}
        a->primary=label(a->main,"",64,266,338,28,TEXT);
        a->secondary=label(a->main,"",72,305,322,20,MUTED);lv_label_set_long_mode(a->secondary,LV_LABEL_LONG_WRAP);
        break;
    case RIO_APP_LEVEL:
        a->art[0]=box(a->main,-60,312,586,220,0x284049);lv_obj_set_style_transform_pivot_x(a->art[0],293,0);lv_obj_set_style_transform_pivot_y(a->art[0],0,0);lv_obj_move_background(a->art[0]);
        {auto* bubble=box(a->main,215,295,36,36,0x7BA9B4,18);a->art[1]=bubble;lv_obj_set_style_bg_grad_color(bubble,rio_theme::color(0x344B55),0);lv_obj_set_style_bg_grad_dir(bubble,LV_GRAD_DIR_VER,0);}
        digits(a,"--",139,GREEN);a->secondary=label(a->main,"Tilt from screen-up",60,239,346,20,MUTED);
        a->detail=label(a->main,"Sensor unavailable",66,281,334,24);a->service_status=label(a->main,"",65,340,336,16,MUTED);break;
    case RIO_APP_NOISE:
        for(int i=0;i<5;i++)a->art[i]=dial(a->main,440-i*30,2,i<2?0x514827:0x3C6650,8,352,true);
        digits(a,"--",139,PINK);a->secondary=label(a->main,"dBFS",70,239,326,24,MUTED);
        a->detail=label(a->main,"Sensor unavailable",65,282,336,20);a->service_status=label(a->main,"Digital level, not dB SPL",72,345,322,16,MUTED);break;
    case RIO_APP_LOCAL_MUSIC:
        a->art[0]=dial(a->main,446,5,PINK,8,352,true);disk(a->main,184,90,98);
        a->utility[0]=lv_image_create(a->main);lv_obj_set_pos(a->utility[0],197,99);
        a->primary=label(a->main,"",68,172,330,24);
        a->secondary=label(a->main,"",68,201,330,18,MUTED);
        a->detail=label(a->main,"",50,232,366,20,BLUE);
        for(auto* o:{a->primary,a->secondary,a->detail})lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
        a->service_status=label(a->main,"",78,264,310,16,MUTED);
        a->service_controls[0]=app_btn(a,LV_SYMBOL_PREV,91,300,76,58,2).o;
        {auto b=app_btn(a,LV_SYMBOL_PLAY,182,294,102,70,1,true);a->action_text=b.t;a->service_controls[1]=b.o;}
        a->service_controls[2]=app_btn(a,LV_SYMBOL_NEXT,299,300,76,58,3).o;
        a->service_controls[3]=app_btn(a,"Stop",177,372,112,42,4).o;break;
    case RIO_APP_PHONE:
        a->primary=label(a->main,"Not linked",62,127,342,32,BLUE);
        a->detail=label(a->main,"Connect in RiOS phone app",68,188,330,20,MUTED);
        a->service_bindings[0]=a->used;a->service_controls[0]=button(a,a->main,"Answer",91,248,132,60,RIO_ACT_PHONE_ANSWER,0,true).o;
        a->service_bindings[1]=a->used;a->service_controls[1]=button(a,a->main,"Hang up",242,248,132,60,RIO_ACT_PHONE_HANGUP).o;
        a->service_status=label(a->main,"Local phone approval required",60,338,346,16,MUTED);break;
    case RIO_APP_AUTOMATIONS:{
        box(a->main,77,123,148,104,CARD,24);box(a->main,241,123,148,104,CARD,24);
        a->primary=label(a->main,"--",80,135,142,32,BLUE);a->secondary=label(a->main,"Schedules",80,180,142,18,MUTED);
        a->utility[0]=label(a->main,"--",244,135,142,32,GREEN);a->utility[1]=label(a->main,"Hooks",244,180,142,18,MUTED);
        a->detail=label(a->main,"Next: --",72,249,322,24,TEXT);
        a->service_status=label(a->main,"",76,298,314,18,MUTED);
        label(a->main,"Manage on computer",78,350,310,16,MUTED);
        break;}
    case RIO_APP_SKILLS:{
        a->service_status=label(a->main,"",76,113,314,20,MUTED);
        data_scroll(a,143,183);
        for(unsigned i=0;i<RIO_MAX_SKILLS;++i){
            a->service_rows[i]=box(a->scroll,18,50*int(i),350,44,CARD,18);
            a->service_titles[i]=label(a->service_rows[i],"",16,11,318,20,TEXT,LV_TEXT_ALIGN_LEFT);
            lv_obj_add_flag(a->service_rows[i],LV_OBJ_FLAG_HIDDEN);
        }
        a->detail=label(a->main,"",73,331,320,16,MUTED);
        a->service_controls[0]=button(a,a->main,"Ask RIO",157,359,152,45,RIO_ACT_CHAT,0,true).o;
        break;}
    case RIO_APP_CONNECTORS:{
        const char* names[]={"GitHub","Gmail","Calendar","Drive","MCP"};
        for(unsigned i=0;i<RIO_CONNECTOR_COUNT;++i){
            auto* row=box(a->main,73,109+45*int(i),320,40,CARD,20);
            a->service_titles[i]=label(row,names[i],16,9,126,18,TEXT,LV_TEXT_ALIGN_LEFT);
            a->service_meta[i]=label(row,"Unknown",144,10,160,16,MUTED,LV_TEXT_ALIGN_RIGHT);
        }
        a->service_status=label(a->main,"Setup on computer",78,331,310,16,MUTED);
        a->service_controls[0]=button(a,a->main,"Ask RIO",157,359,152,45,RIO_ACT_CHAT,0,true).o;
        break;}
    case RIO_APP_CAMERA:show_pair(a,LV_SYMBOL_IMAGE,"Camera unavailable","Connect the RIO gateway.","No camera access");break;
    default:show_pair(a,LV_SYMBOL_LIST,"RiOS Watch",m->device_profile==RIO_PROFILE_WAVESHARE_146?"Waveshare 1.46 · 412 x 412":"Native LVGL reference","RiOS " RIO_VERSION);break;
    }
}
void clear_fields(AppView* a){
    a->scroll=a->title=a->clock=a->primary=a->secondary=a->detail=a->action_text=a->arc=a->plus=a->minus=a->reset=a->calendar=nullptr;
    a->service_layout=false;a->service_status=a->service_end=nullptr;for(unsigned i=0;i<8;++i){a->notification_cta[i]=a->service_rows[i]=a->service_titles[i]=a->service_bodies[i]=a->service_meta[i]=nullptr;}for(auto& p:a->service_controls)p=nullptr;
    for(auto&p:a->utility)p=nullptr;for(auto&p:a->art)p=nullptr;
    a->sand=1.f;a->agenda=false;a->gallery_n=0;a->used=0;a->timer_max=0;a->calendar_day=-1;a->focus=0xff;for(auto& z:a->zones)z=nullptr;
}
void build(AppView* a,const RioModel* m){
    if(a->main)lv_obj_delete(a->main);
    clear_fields(a);a->profile=m->device_profile;a->page=m->page;a->app=m->page==RIO_MUSIC?RIO_APP_MUSIC:m->app;
    a->main=box(a->view,0,0,RIO_W,RIO_H,BG);
    if(m->page==RIO_APPS)gallery(a,m);else detail(a,m);
}
void update_primary_binding(AppView* a,bool ringing){
    for(size_t i=0;i<a->used;i++){auto& b=a->binding[i];
        if(b.action==RIO_ACT_APP_ACTION && (b.value>>16)==(uint32_t)a->app && ((b.value&0xFFFFu)==1||(b.value&0xFFFFu)==5))
            b.value=enc(a->app,ringing?5:1);
    }
}
void update(AppView* a,const RioModel* m){
    text(a->clock,m->time[0]?m->time:"--:--");
    if(a->page==RIO_APPS){gallery_focus(a,m->app_focus);return;}
    char buf[80];
    switch(a->app){
    case RIO_APP_CLOCK:numeral(a->primary,m->time[0]?m->time:"--:--");text(a->secondary,m->date[0]?m->date:"Date not synced");break;
    case RIO_APP_TIMER:{
        std::snprintf(buf,sizeof buf,"%02u:%02u",unsigned(m->timer_seconds)/60,unsigned(m->timer_seconds)%60);numeral(a->primary,buf);
        const float sand=std::clamp(float(m->timer_seconds)/std::max<uint32_t>(1u,a->timer_max),0.f,1.f);
        if(a->sand!=sand){a->sand=sand;lv_obj_invalidate(a->art[0]);}
        if(a->art[1]){if(m->timer_running)lv_obj_remove_flag(a->art[1],LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(a->art[1],LV_OBJ_FLAG_HIDDEN);}
        if(!m->timer_running)a->timer_max=std::max<unsigned>(m->timer_seconds,1);
        if(a->arc){lv_arc_set_range(a->arc,0,std::max<unsigned>(a->timer_max,1));lv_arc_set_value(a->arc,std::min<unsigned>(m->timer_seconds,a->timer_max));}
        text(a->secondary,m->timer_ringing?"Time is up":m->timer_running?"Counting down":"Adjust countdown");
        text(a->action_text,m->timer_ringing?"Dismiss":m->timer_running?"Pause":"Start");update_primary_binding(a,m->timer_ringing);
        if(a->plus&&a->minus){
            if(m->timer_running||m->timer_ringing){lv_obj_add_state(a->plus,LV_STATE_DISABLED);lv_obj_add_state(a->minus,LV_STATE_DISABLED);}
            else{lv_obj_remove_state(a->plus,LV_STATE_DISABLED);lv_obj_remove_state(a->minus,LV_STATE_DISABLED);}
        }break;}
    case RIO_APP_STOPWATCH:
        for(int i=0;i<4;i++)if(a->art[i])lv_arc_set_value(a->art[i],std::clamp(int(m->stopwatch_seconds)-i*60,0,60)*100/60);
        if(m->stopwatch_seconds>=3600)std::snprintf(buf,sizeof buf,"%u:%02u:%02u",unsigned(m->stopwatch_seconds/3600),unsigned(m->stopwatch_seconds/60%60),unsigned(m->stopwatch_seconds%60));
        else std::snprintf(buf,sizeof buf,"%02u:%02u",unsigned(m->stopwatch_seconds/60),unsigned(m->stopwatch_seconds%60));
        numeral(a->primary,buf);{const bool limited=m->stopwatch_seconds==359999&&m->stopwatch_centi==99;text(a->secondary,limited?"Limit reached · Reset":m->stopwatch_running?"Running":"Elapsed time");text(a->action_text,m->stopwatch_running?"Pause":"Start");control_enabled(lv_obj_get_parent(a->action_text),!limited);}break;
    case RIO_APP_ALARM:
        std::snprintf(buf,sizeof buf,"%02u:%02u",unsigned(m->alarm_minutes%1440/60),unsigned(m->alarm_minutes%60));numeral(a->primary,buf);
        text(a->secondary,m->alarm_ringing?"Alarm ringing":m->alarm_enabled?"Every day • On":"Every day • Off");
        text(a->action_text,m->alarm_ringing?"Dismiss":m->alarm_enabled?"Disable":"Enable");update_primary_binding(a,m->alarm_ringing);break;
    case RIO_APP_SETTINGS:
        std::snprintf(buf,sizeof buf,"%s %u%%",m->muted?"Muted":"Sound",unsigned(m->volume));
        text(a->secondary,buf);text(a->action_text,m->muted?"Unmute":"Mute");break;
    case RIO_APP_MUSIC:{
        if(!a->service_layout){text(a->primary,m->track[0]?m->track:"No track");text(a->secondary,m->artist[0]?m->artist:"Pair your phone");text(a->action_text,m->playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY);break;}
        const auto&s=m->watch_services;const bool live=s.music_status==RIO_DATA_AVAILABLE;
        const bool selected=live&&s.music_selected_valid;
        if(a->art[0])lv_arc_set_value(a->art[0],selected&&s.music_selected.duration_ms&&s.music_position_ms>=0?std::clamp(int(100.0*s.music_position_ms/s.music_selected.duration_ms),0,100):0);
        text(a->primary,selected?s.music_selected.title:"No track");text(a->secondary,selected?s.music_selected.artist:live?"Choose a track":"Pair your phone");
        if(selected&&s.music_selected.duration_ms){const unsigned d=s.music_selected.duration_ms/1000;if(s.music_position_ms<0)std::snprintf(buf,sizeof buf,"--:-- / %u:%02u",d/60,d%60);else{unsigned t=unsigned(s.music_position_ms/1000);std::snprintf(buf,sizeof buf,"%u:%02u / %u:%02u",t/60,t%60,d/60,d%60);}text(a->detail,buf);}else text(a->detail,"");
        text(a->action_text,live&&s.music_playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY);
        if(live&&s.music_volume<=100){std::snprintf(buf,sizeof buf,"%u%%",s.music_volume);text(a->service_status,buf);}else text(a->service_status,"--%");
        for(int i=0;i<5;++i)control_enabled(a->service_controls[i],live&&(i<3?selected:s.music_volume<=100));
        for(unsigned i=0;i<8;++i){bool v=live&&i<s.playlist_count;show_row(a,i,v,v?s.playlist[i].id:0,v);if(v){text(a->service_titles[i],s.playlist[i].title);text(a->service_bodies[i],s.playlist[i].artist);}}
        if(a->service_end)lv_obj_set_y(a->service_end,live&&s.playlist_count?int(s.playlist_count)*73+38:0);
        break;}
    case RIO_APP_WEATHER:{
        const auto&w=m->watch_services.weather;control_enabled(a->utility[0],m->online&&!m->demo);
        if(w.status==RIO_DATA_UNAVAILABLE||(w.status==RIO_DATA_STALE&&!w.location[0])){numeral(a->primary,"--");text(a->secondary,w.status==RIO_DATA_STALE?"Weather stale":"No weather data");text(a->detail,w.status==RIO_DATA_STALE?"Needs refresh":"Connect a provider");text(a->service_status,w.status==RIO_DATA_STALE?"Open-Meteo":"");}
        else{std::snprintf(buf,sizeof buf,"%.1f",double(w.temperature_c));numeral(a->primary,buf);text(a->secondary,w.location);text(a->detail,w.description[0]?w.description:"Temperature in Celsius");text(a->service_status,w.status==RIO_DATA_STALE?"Open-Meteo • stale • °C":"Open-Meteo • °C");}break;}
    case RIO_APP_NOTIFICATIONS:{
        const auto&s=m->watch_services;const bool live=s.notifications_status==RIO_DATA_AVAILABLE;
        if(live&&s.notification_count){std::snprintf(buf,sizeof buf,"%u unread",s.unread);text(a->service_status,buf);}else text(a->service_status,"");
        const bool empty=!live||s.notification_count==0;
        for(auto* o:{a->utility[0],a->primary,a->secondary}){if(empty)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);}
        text(a->primary,live?"All caught up":!m->online?"Gateway offline":s.notifications_status==RIO_DATA_STALE?"Notifications stale":"Not available");
        if(!m->online&&m->offline_cue_count){std::snprintf(buf,sizeof buf,"%u saved offline cues",unsigned(m->offline_cue_count));text(a->secondary,buf);}
        else text(a->secondary,live?"Task updates and reminders appear here.":!m->online?"Reconnect the RIO gateway.":s.notifications_status==RIO_DATA_STALE?"Waiting for a current snapshot.":"No notification service data.");
        for(unsigned i=0;i<8;++i){const bool v=live&&i<s.notification_count;show_row(a,i,v,v?s.notifications[i].id:0,v&&!s.notifications[i].read);if(v){auto&n=s.notifications[i];text(a->service_titles[i],n.title);text(a->service_bodies[i],n.body);char arrived[32]{};std::snprintf(buf,sizeof buf,"%s\n%s",n.app[0]?n.app:"Unknown source",notice_time(m,n.received_at,arrived,sizeof arrived));text(a->service_meta[i],buf);
            if(a->notification_cta[i]){
              auto* c=lv_obj_get_child(a->notification_cta[i],0);text(c,n.read?"Read":"Mark read");
            }}}if(a->service_end)lv_obj_set_y(a->service_end,live&&s.notification_count?int(s.notification_count)*187+70:0);break;}
    case RIO_APP_LEVEL:{
        const auto&s=m->watch_services;const auto& local=m->local_sensors;const bool local_valid=local.valid&RIO_SENSOR_ACCEL;const bool valid=local_valid||(m->device_profile!=RIO_PROFILE_WAVESHARE_146&&available(s.accel_x_g)&&available(s.accel_y_g)&&available(s.accel_z_g));
        const double x=local_valid?local.accel_x_g:s.accel_x_g.value,y=local_valid?local.accel_y_g:s.accel_y_g.value,z=local_valid?local.accel_z_g:s.accel_z_g.value,n=std::sqrt(x*x+y*y+z*z);
        if(a->art[0]&&a->art[1]){if(valid&&n>=0.8&&n<=1.2){lv_obj_remove_flag(a->art[0],LV_OBJ_FLAG_HIDDEN);lv_obj_remove_flag(a->art[1],LV_OBJ_FLAG_HIDDEN);lv_obj_set_style_transform_rotation(a->art[0],int(std::clamp(std::atan2(x,std::abs(z))*1800/3.141592653589793,-250.,250.)),0);lv_obj_set_x(a->art[1],215+int(std::clamp(x,-0.9,0.9)*95));lv_obj_set_y(a->art[1],295+int(std::clamp(y,-0.9,0.9)*45));}else{lv_obj_add_flag(a->art[0],LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(a->art[1],LV_OBJ_FLAG_HIDDEN);}}
        if(valid&&n>=0.8&&n<=1.2){const double deg=std::acos(std::clamp(z/n,-1.0,1.0))*180.0/3.141592653589793;std::snprintf(buf,sizeof buf,"%.1f",deg);numeral(a->primary,buf);text(a->detail,local_valid?"Local IMU":"Remote reading");std::snprintf(buf,sizeof buf,"%.2f / %.2f / %.2f g",x,y,z);text(a->service_status,buf);}else{numeral(a->primary,"--");text(a->detail,valid?"Hold still":"Sensor unavailable");text(a->service_status,"");}break;}
    case RIO_APP_NOISE:{const auto& nr=m->watch_services.noise_dbfs;const bool nv=(m->local_sensors.valid&RIO_SENSOR_NOISE)||current_or_stale(nr);const float noise=(m->local_sensors.valid&RIO_SENSOR_NOISE)?m->local_sensors.noise_dbfs:nr.value;for(int i=0;i<5;i++)if(a->art[i])lv_arc_set_value(a->art[i],nv?std::clamp(int((noise+100)/20*100)-i*100,0,100):0);if(m->local_sensors.valid&RIO_SENSOR_NOISE){std::snprintf(buf,sizeof buf,"%.1f",double(m->local_sensors.noise_dbfs));numeral(a->primary,buf);text(a->detail,"Local mic digital level");break;}const auto&n=m->watch_services.noise_dbfs;if(current_or_stale(n)){std::snprintf(buf,sizeof buf,"%.1f",double(n.value));numeral(a->primary,buf);text(a->detail,n.status==RIO_DATA_STALE?"Stale reading":"Reported reading");}else{numeral(a->primary,"--");text(a->detail,"Sensor unavailable");}break;}
    case RIO_APP_WORKOUT:case RIO_APP_HEALTH_HISTORY:rio_fitness_view_refresh(a->utility[5],m);break;
    case RIO_APP_LOCAL_MUSIC:{
        const auto v=rio_local_view();
        if(a->art[0])lv_arc_set_value(a->art[0],v.duration_ms?std::clamp(int(100.0*v.position_ms/v.duration_ms),0,100):0);
        if(v.track&&v.track->cover){
            lv_image_set_src(a->utility[0],v.track->cover);
            lv_obj_remove_flag(a->utility[0],LV_OBJ_FLAG_HIDDEN);
        }else lv_obj_add_flag(a->utility[0],LV_OBJ_FLAG_HIDDEN);
        text(a->primary,v.track?v.track->title:"No local playlist");
        text(a->secondary,v.track?v.track->artist:"Select files on your device");
        text(a->detail,v.speaker_busy?"Speaker busy · voice or alert":v.state==RioPlayState::Error?"Audio unavailable":v.lyric);
        unsigned t=v.position_ms/1000,d=v.duration_ms/1000;
        std::snprintf(buf,sizeof buf,"%u / %u    %u:%02u / %u:%02u",v.index+1,v.count,t/60,t%60,d/60,d%60);
        text(a->service_status,v.track?buf:"");
        text(a->action_text,v.state==RioPlayState::Playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY);
        for(int i=0;i<4;i++)control_enabled(a->service_controls[i],v.track!=nullptr&&(i!=1||!v.speaker_busy));
        break;}
    case RIO_APP_CAMERA:{
        const bool live=m->online&&!m->demo;
        const bool linked=live&&m->watch_services_seq&&m->watch_services.phone.connected;
        text(a->primary,!live?"Gateway offline":!m->watch_services_seq?"Phone status unknown":linked?"Phone connected":"Phone not connected");
        text(a->secondary,linked?"Remote shutter is not available on this watch.":!live?"Reconnect to check phone status.":"Connect the RiOS phone companion.");
        text(a->detail,"No camera access");
        break;}
    case RIO_APP_PHONE:{
        const auto& p=m->watch_services.phone;const char* states[]={"Unavailable","No ongoing call","Incoming call","In call","On hold","Dialing"};
        const bool live=m->online&&!m->demo&&m->watch_services_seq;
        text(a->primary,!m->online||m->demo?"Gateway offline":!m->watch_services_seq?"Status unknown":p.connected&&p.state<=RIO_CALL_DIALING?states[p.state]:"Not linked");
        const char* reason=p.link_state==RIO_PHONE_LINK_LEASE_EXPIRED?"Lease expired. Pair again":p.link_state==RIO_PHONE_LINK_HEARTBEAT_LOST?"Link lost. Pair again":p.link_state==RIO_PHONE_LINK_REVOKED?"Access revoked":"Open RiOS companion";
        text(a->detail,!live?"Reconnect to check":!p.connected?reason:p.pending?"Confirm on phone":p.control?"Review the actual call":"Status only");
        if(live&&p.connected&&p.link_state==RIO_PHONE_LINK_CONNECTED&&!p.control&&!p.pending){
          if(p.lease_seconds<60)text(a->service_status,"Lease under 1 min");
          else{std::snprintf(buf,sizeof buf,"Lease %u min left",unsigned((p.lease_seconds+59)/60));text(a->service_status,buf);}
        }else text(a->service_status,live&&p.connected?"Local phone approval required":"");
        control_enabled(a->service_controls[0],live&&rio_phone_can_answer(&p));
        control_enabled(a->service_controls[1],live&&rio_phone_can_hangup(&p));
        a->binding[a->service_bindings[0]].value=m->watch_services_seq;a->binding[a->service_bindings[1]].value=m->watch_services_seq;
        break;}
    case RIO_APP_AUTOMATIONS:{
        const auto& x=m->watch_services.automations;
        const bool live=m->online&&!m->demo&&m->watch_services_seq&&rio_automation_valid(&x);
        if(live){
            std::snprintf(buf,sizeof buf,"%u",unsigned(x.schedules));text(a->primary,buf);
            std::snprintf(buf,sizeof buf,"%u",unsigned(x.hooks));text(a->utility[0],buf);
            if(x.next_in_s<0)text(a->detail,"No upcoming schedule");
            else if(x.next_in_s<60)text(a->detail,"Next: under 1 min");
            else if(x.next_in_s<3600){std::snprintf(buf,sizeof buf,"Next: %u min",unsigned(x.next_in_s/60));text(a->detail,buf);}
            else if(x.next_in_s<86400){std::snprintf(buf,sizeof buf,"Next: %uh %um",unsigned(x.next_in_s/3600),unsigned(x.next_in_s/60%60));text(a->detail,buf);}
            else{std::snprintf(buf,sizeof buf,"Next: %u days",unsigned(x.next_in_s/86400));text(a->detail,buf);}
            std::snprintf(buf,sizeof buf,"%u pending jobs",unsigned(x.pending));text(a->service_status,buf);
        }else{text(a->primary,"--");text(a->utility[0],"--");text(a->detail,"Automations unavailable");text(a->service_status,"Reconnect gateway");}
        break;}
    case RIO_APP_SKILLS:{
        const bool live=m->online&&!m->demo&&m->watch_services_seq;
        const auto& s=m->watch_services.skills;
        if(!live)text(a->service_status,"Gateway offline");
        else if(s.state==RIO_SKILLS_NOT_CONFIGURED)text(a->service_status,"Configure skills on PC");
        else if(s.state!=RIO_SKILLS_CONFIGURED)text(a->service_status,"Skills unavailable");
        else {std::snprintf(buf,sizeof buf,"%u%s selected skills",unsigned(s.count),s.truncated?"+":"");text(a->service_status,buf);}
        for(unsigned i=0;i<RIO_MAX_SKILLS;++i){
            const bool show=live&&s.state==RIO_SKILLS_CONFIGURED&&i<s.count;
            if(show){lv_obj_remove_flag(a->service_rows[i],LV_OBJ_FLAG_HIDDEN);text(a->service_titles[i],s.aliases[i]);}
            else lv_obj_add_flag(a->service_rows[i],LV_OBJ_FLAG_HIDDEN);
        }
        text(a->detail,live&&s.state==RIO_SKILLS_CONFIGURED?(s.truncated?"More on PC. Say: skill name":"Say: skill name + task"):"");
        control_enabled(a->service_controls[0],live&&s.state==RIO_SKILLS_CONFIGURED&&s.count>0);
        break;}
    case RIO_APP_CONNECTORS:{
        const bool live=m->online&&!m->demo&&m->watch_services_seq;
        const char* states[]={"Unknown","Unavailable","Not configured","Not checked","Connected","Reauthorize"};
        for(unsigned i=0;i<RIO_CONNECTOR_COUNT;++i){
            unsigned c=unsigned(m->watch_services.connectors[i]);if(c>RIO_CONNECTOR_REAUTHORIZE)c=RIO_CONNECTOR_UNKNOWN;
            text(a->service_meta[i],!live?"Offline":states[c]);
            if(a->service_meta[i])lv_obj_set_style_text_color(a->service_meta[i],rio_theme::color(live&&c==RIO_CONNECTOR_VERIFIED?GREEN:live&&(c==RIO_CONNECTOR_UNVERIFIED||c==RIO_CONNECTOR_REAUTHORIZE)?YELLOW:MUTED),0);
        }
        text(a->service_status,live?"Owner-approved. Setup on PC":"Reconnect the gateway");
        control_enabled(a->service_controls[0],live);
        break;}
    case RIO_APP_CALCULATOR:
        if(a->primary)lv_obj_set_style_text_font(a->primary,font(std::strlen(m->calc.display)>8?24:42),0);text(a->primary,m->calc.display);break;
    case RIO_APP_FLASHLIGHT:
        lv_obj_set_style_bg_color(a->main,rio_theme::color(m->flashlight?0xFFFFFF:BG),0);
        if(a->title)lv_obj_set_style_text_color(a->title,rio_theme::color(m->flashlight?0x111111:TEXT),0);
        if(a->clock)lv_obj_set_style_text_color(a->clock,rio_theme::color(m->flashlight?0x444444:MUTED),0);
        if(a->utility[0])lv_obj_set_style_bg_color(a->utility[0],rio_theme::color(m->flashlight?0xFFFFFF:CARD),0);
        if(a->primary){lv_obj_set_style_text_color(a->primary,rio_theme::color(m->flashlight?0x111111:BLUE),0);text(a->primary,m->flashlight?"Light on":"Screen light");}
        text(a->action_text,m->flashlight?"Off":"On");break;
    case RIO_APP_CONTROLS:
        if(m->display_control_available){std::snprintf(buf,sizeof buf,"%u%%",unsigned(m->brightness));text(a->primary,buf);}else text(a->primary,"--%");
        control_enabled(a->utility[0],m->display_control_available);control_enabled(a->utility[1],m->display_control_available);
        text(a->utility[2],m->muted?"Muted":"Sound");text(a->utility[3],m->dnd?"DND on":"DND off");
        text(a->service_status,m->display_control_available?"Board display control":"Brightness driver unavailable");
        text(a->detail,m->prefs_storage_error?"Settings storage error":m->prefs_storage_available?"Device settings storage":"Settings for this session");break;
    case RIO_APP_HEALTH:{
        const auto& s=m->local_sensors;
        if(s.valid&RIO_SENSOR_HEART){std::snprintf(buf,sizeof buf,"%0.f",double(s.heart_bpm));text(a->utility[0],buf);}else text(a->utility[0],"--");
        if(s.valid&RIO_SENSOR_SPO2){std::snprintf(buf,sizeof buf,"%0.f",double(s.spo2_pct));text(a->utility[1],buf);}else text(a->utility[1],"--");
        if(s.valid&RIO_SENSOR_STEPS){std::snprintf(buf,sizeof buf,"%lu",(unsigned long)s.steps_today);text(a->utility[2],buf);}else text(a->utility[2],"--");
        text(a->detail,(s.valid&(RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS))?"Sensor report, not medical advice":"Requires actual sensors");break;}
    case RIO_APP_BATTERY:
        if(m->device_profile==RIO_PROFILE_WAVESHARE_146){if(m->local_sensors.valid&RIO_SENSOR_VOLTAGE){std::snprintf(buf,sizeof buf,"%.2f V",m->local_sensors.battery_mv/1000.f);numeral(a->primary,buf);text(a->secondary,"Battery voltage");text(a->detail,"Charge level not measured");}else{numeral(a->primary,"-- V");text(a->secondary,"Battery voltage unavailable");text(a->detail,"No local reading");}if(a->arc)lv_arc_set_value(a->arc,0);break;}
        if(m->local_sensors.valid&RIO_SENSOR_BATTERY){const auto&s=m->local_sensors;unsigned pct=unsigned(std::round(s.battery_pct));std::snprintf(buf,sizeof buf,"%u%%",pct);numeral(a->primary,buf);text(a->secondary,"Local device battery");text(a->detail,s.valid&RIO_SENSOR_CHARGING?(s.charging?"Charging":"Not charging"):"Charging status unknown");if(a->arc)lv_arc_set_value(a->arc,pct);break;}
        if(current_or_stale(m->watch_services.battery_pct)){const auto&s=m->watch_services;const unsigned pct=unsigned(std::round(s.battery_pct.value));std::snprintf(buf,sizeof buf,"%u%%",pct);numeral(a->primary,buf);text(a->secondary,s.battery_pct.status==RIO_DATA_STALE?"Stale reading":"Device battery");text(a->detail,available(s.charging)?s.charging.value>0.5?"Charging":"Not charging":"Charging status unknown");if(a->arc)lv_arc_set_value(a->arc,pct);break;}
        if(m->demo && m->battery<=100){std::snprintf(buf,sizeof buf,"%u%%",std::min<unsigned>(m->battery,100));numeral(a->primary,buf);text(a->secondary,"Preview value");text(a->detail,"Not measured on a watch");}
        else if(m->battery<=100){std::snprintf(buf,sizeof buf,"%u%%",unsigned(m->battery));numeral(a->primary,buf);text(a->secondary,"Battery");text(a->detail,"Reported by the device");}
        else {numeral(a->primary,"--%");text(a->secondary,"Battery not connected");text(a->detail,"Requires a real battery monitor");}
        if(a->arc)lv_arc_set_value(a->arc,m->battery<=100?m->battery:0);break;
    case RIO_APP_WORLD_CLOCK:{
        std::time_t now{};std::tm t{};
        for(int i=0;i<3;i++){
            if(valid_time(m,now,t)){std::time_t shifted=now+(i==0?0:i==1?8:9)*3600;auto* utc=std::gmtime(&shifted);
                if(utc){std::snprintf(buf,sizeof buf,"%02d:%02d",utc->tm_hour,utc->tm_min);text(a->zones[i],buf);}else text(a->zones[i],"--:--");
            }else text(a->zones[i],"Sync time");
        }break;}
    case RIO_APP_CALENDAR:{
        if(a->agenda!=m->calendar_agenda){build(a,m);update(a,m);break;}
        if(a->art[0]){
          std::time_t now{};std::tm tm{};const bool valid=valid_time(m,now,tm);
          lv_arc_set_value(a->art[0],valid?(tm.tm_hour*60+tm.tm_min)*100/1440:0);
          const int64_t day=int64_t(now)-tm.tm_hour*3600-tm.tm_min*60-tm.tm_sec;
          for(int i=0;i<RIO_MAX_EVENTS&&i<8;++i){auto* ring=a->art[i+1];if(!ring)continue;
            const auto& svc=m->watch_services;const auto& ev=svc.calendar[i];
            if(!valid||svc.calendar_status!=RIO_DATA_AVAILABLE||i>=svc.calendar_count||ev.ends_at<=day||ev.starts_at>=day+86400){lv_obj_add_flag(ring,LV_OBJ_FLAG_HIDDEN);continue;}
            const int start=int(std::clamp<int64_t>(ev.starts_at-day,0,86400)*360/86400);
            const int end=int(std::clamp<int64_t>(ev.ends_at-day,0,86400)*360/86400);
            lv_arc_set_bg_angles(ring,start,std::min(360,std::max(start+1,end)));lv_obj_remove_flag(ring,LV_OBJ_FLAG_HIDDEN);
          }
        }
        if(a->agenda){
          const auto& svc=m->watch_services;const bool live=svc.calendar_status==RIO_DATA_AVAILABLE;
          text(a->service_status,!live?"No calendar import":!svc.calendar_count?"No upcoming events":"Upcoming events");
          for(unsigned i=0;i<RIO_MAX_EVENTS;i++){
            auto* row=a->service_rows[i];if(!row)continue;if(!live||i>=svc.calendar_count){lv_obj_add_flag(row,LV_OBJ_FLAG_HIDDEN);continue;}
            lv_obj_remove_flag(row,LV_OBJ_FLAG_HIDDEN);const auto& e=svc.calendar[i];text(a->service_titles[i],e.title);
            const int offset=m->civil_time_valid?m->utc_offset_minutes:0;
            std::time_t stamp=std::time_t(e.starts_at+int64_t(offset)*60);auto* t=std::gmtime(&stamp);
            if(t)std::snprintf(buf,sizeof buf,"%02d/%02d  %02d:%02d %s",t->tm_mon+1,t->tm_mday,t->tm_hour,t->tm_min,m->civil_time_valid?"local":"UTC");else std::snprintf(buf,sizeof buf,"Time unavailable");
            text(a->service_bodies[i],buf);
          }break;
        }
#if LV_USE_CALENDAR
        std::time_t now{};std::tm t{};
        const bool synced=valid_time(m,now,t);
        if(synced!=bool(a->calendar)){build(a,m);break;}
        if(synced&&a->calendar){const int day=(t.tm_year+1900)*10000+(t.tm_mon+1)*100+t.tm_mday;
            if(day!=a->calendar_day){a->calendar_day=day;lv_calendar_set_today_date(a->calendar,t.tm_year+1900,t.tm_mon+1,t.tm_mday);}
        }else
#endif
        if(!a->calendar)text(a->primary,m->date);break;}
    default:break;
    }
}
void destroy(lv_event_t* e){
    if(lv_event_get_code(e)==LV_EVENT_DELETE)delete static_cast<AppView*>(lv_event_get_user_data(e));
}
}
extern "C" lv_obj_t* rio_apps_create(lv_obj_t* parent,const RioModel* m,RioCallbacks cb){
    if(!parent||!m)return nullptr;
    auto* a=new(std::nothrow) AppView{};if(!a)return nullptr;
    a->cb=cb;a->view=box(parent,0,0,RIO_W,RIO_H,BG);lv_obj_set_user_data(a->view,a);
    lv_obj_add_event_cb(a->view,destroy,LV_EVENT_DELETE,a);
    build(a,m);update(a,m);return a->view;
}
extern "C" void rio_apps_refresh(lv_obj_t* view,const RioModel* m){
    if(!view||!m)return;
    auto* a=static_cast<AppView*>(lv_obj_get_user_data(view));if(!a)return;
    const RioApp app=m->page==RIO_MUSIC?RIO_APP_MUSIC:m->app;
    if(a->profile!=m->device_profile||a->page!=m->page||(m->page==RIO_APPS&&a->gallery_group!=rio_launcher::catalog(m->device_profile,rio_local_view().count>0).group(m->app_focus))||(m->page!=RIO_APPS&&a->app!=app))build(a,m);
    update(a,m);
}
