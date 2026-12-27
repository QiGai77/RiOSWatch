#include "rio_aod.h"
#include "lvgl.h"
#include <cstring>
namespace {
lv_obj_t* overlay=nullptr;lv_obj_t* clock_text=nullptr;RioAodWake cb=nullptr;void* ctx=nullptr;uint32_t last_minute=UINT32_MAX;char last_time[8]{};
void wake(lv_event_t*){if(cb)cb(ctx);}void gone(lv_event_t*){overlay=nullptr;clock_text=nullptr;}
}
bool rio_aod_update(bool visible,const char* hhmm,uint32_t minute,RioAodWake w,void* arg){
 if(!visible){if(overlay)lv_obj_add_flag(overlay,LV_OBJ_FLAG_HIDDEN);return true;}
 if(!overlay){auto top=lv_layer_top();if(!top)return false;overlay=lv_obj_create(top);if(!overlay)return false;
 lv_obj_set_size(overlay,LV_PCT(100),LV_PCT(100));lv_obj_center(overlay);
 lv_obj_set_style_bg_color(overlay,lv_color_hex(0),0);lv_obj_set_style_bg_opa(overlay,LV_OPA_COVER,0);
 lv_obj_set_style_border_width(overlay,0,0);lv_obj_set_style_radius(overlay,0,0);lv_obj_set_style_pad_all(overlay,0,0);
 lv_obj_remove_flag(overlay,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(overlay,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_event_cb(overlay,wake,LV_EVENT_CLICKED,nullptr);lv_obj_add_event_cb(overlay,gone,LV_EVENT_DELETE,nullptr);
 clock_text=lv_label_create(overlay);if(!clock_text){lv_obj_delete(overlay);return false;}
 lv_obj_set_style_text_font(clock_text,&lv_font_montserrat_28,0);lv_obj_set_style_text_color(clock_text,lv_color_hex(0x8b9aa8),0);last_minute=UINT32_MAX;last_time[0]=0;}
 cb=w;ctx=arg;if(lv_obj_has_flag(overlay,LV_OBJ_FLAG_HIDDEN)){lv_obj_remove_flag(overlay,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(overlay);}
 if(!hhmm||strnlen(hhmm,8)>=8)hhmm="--:--";if(strcmp(hhmm,last_time)){strcpy(last_time,hhmm);lv_label_set_text(clock_text,last_time);}
 if(minute!=last_minute){static const int16_t x[8]={-8,-4,0,4,8,4,0,-4},y[8]={0,4,8,4,0,-4,-8,-4};lv_obj_align(clock_text,LV_ALIGN_CENTER,x[minute%8],y[minute%8]);last_minute=minute;}return true;
}
