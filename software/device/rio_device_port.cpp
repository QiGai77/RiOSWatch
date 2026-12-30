#include "rio_device_port.h"
#include <stdint.h>
#include <limits.h>

namespace {
RioDeviceConfig c{};
RioDeviceStats stats{};
lv_display_t* display=nullptr;
lv_indev_t* pointer=nullptr;
bool polling=false;
bool pending=false;
bool touch_down=false,touch_blocked=false;
int32_t last_x=0,last_y=0;
uint8_t last_volume=255;
bool last_mute=false;
constexpr uint32_t limit=60000U;

void count(bool ok) {
 uint32_t& n=ok?stats.completed_flushes:stats.failed_flushes;
 if(n<UINT32_MAX)++n;
}
bool aligned(void* ptr) {
 return ptr && !(reinterpret_cast<uintptr_t>(ptr)%LV_DRAW_BUF_ALIGN);
}
bool nonoverlap(void* a,void* b,uint32_t bytes) {
 auto x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
 if(x>UINTPTR_MAX-bytes||y>UINTPTR_MAX-bytes)return false;
 return x+bytes<=y||y+bytes<=x;
}
void drain(lv_display_t* d) {
 if(pending) {
  bool ok=c.wait(c.driver_ctx);
  pending=false;stats.transfer_pending=false;count(ok);
 }
 lv_display_flush_ready(d);
}
void wait_cb(lv_display_t* d) { drain(d); }
void rounder_cb(lv_event_t* e) {
 auto* area=static_cast<lv_area_t*>(lv_event_get_param(e));
 if(area&&c.rounder)c.rounder(&area->x1,&area->y1,&area->x2,&area->y2,c.driver_ctx);
}
void flush_cb(lv_display_t* d,const lv_area_t* area,uint8_t* pixels) {
 // Guard against accidental second transfer; LVGL's wait_cb normally drains first.
 if(pending){drain(d);count(false);return;}
 auto* active=lv_display_get_buf_active(d);
 if(!area||!pixels||!active||area->x1<0||area->y1<0||area->x2>=RIO_W||area->y2>=RIO_H||
    area->x2<area->x1||area->y2<area->y1) {
  count(false);lv_display_flush_ready(d);return;
 }
 uint32_t row=uint32_t(area->x2-area->x1+1)*2U;
 uint32_t height=uint32_t(area->y2-area->y1+1);
 uint32_t stride=active->header.stride;
 if(stride<row||height>c.draw_bytes_each/stride) {
  count(false);lv_display_flush_ready(d);return;
 }
 bool ok=c.flush(area->x1,area->y1,area->x2,area->y2,pixels,stride,c.driver_ctx);
 if(c.wait&&ok){pending=true;stats.transfer_pending=true;return;}
 count(ok);lv_display_flush_ready(d);
}
void touch_cb(lv_indev_t* indev,lv_indev_data_t* data) {
 bool pressed=false;int32_t x=last_x,y=last_y;
 const bool valid=c.touch&&c.touch(&x,&y,&pressed,c.driver_ctx)&&
                  x>=0&&y>=0&&x<RIO_W&&y<RIO_H;
 if(!valid){
  // Transport failure is not evidence that the finger was lifted. Mark the
  // active gesture lost, not clicked, and quarantine the contact until a
  // valid no-touch sample. This also covers bogus coordinates on recovery.
  if(touch_down)lv_indev_wait_release(indev);
  touch_blocked=true;pressed=false;
 }else if(touch_blocked){
  if(!pressed)touch_blocked=false;
  pressed=false;
 }else{
  last_x=x;last_y=y;
 }
 touch_down=pressed;
 data->point.x=last_x;data->point.y=last_y;
 data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
void apply_audio() {
 const RioModel* m=rio_app_model();
 if(c.volume && (last_volume!=m->volume || last_mute!=m->muted)) {
  last_volume=m->volume;last_mute=m->muted;
  c.volume(last_volume,last_mute,c.driver_ctx);
 }
}
bool poll_elapsed(uint32_t elapsed,uint32_t graphics_elapsed){
 if(!stats.initialized||polling)return false;
 polling=true;lv_tick_inc(graphics_elapsed);lv_timer_handler();rio_app_tick(elapsed);
 // Drain before returning; no DMA-owned buffer crosses sleep or a new poll.
 if(pending)drain(display);apply_audio();polling=false;return true;
}
}
extern "C" {
uint32_t rio_device_buffer_bytes(uint16_t rows) {
 if(!rows||rows>RIO_H)return 0;
 return LV_DRAW_BUF_SIZE(RIO_W,rows,LV_COLOR_FORMAT_RGB565);
}
bool rio_device_init(const RioDeviceConfig* cfg) {
 if(stats.initialized||polling||lv_is_initialized()||!cfg||!cfg->flush||
    !aligned(cfg->draw_a)||!aligned(cfg->draw_b)||
    cfg->draw_bytes_each<rio_device_buffer_bytes(1)||
    cfg->draw_bytes_each>rio_device_buffer_bytes(RIO_H)||
    !nonoverlap(cfg->draw_a,cfg->draw_b,cfg->draw_bytes_each))return false;
 c=*cfg;pending=false;touch_down=false;touch_blocked=false;stats={};lv_init();
 display=lv_display_create(RIO_W,RIO_H);
 if(!display){lv_deinit();return false;}
 lv_display_set_default(display);
 lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(display,c.draw_a,c.draw_b,c.draw_bytes_each,LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(display,flush_cb);
 if(c.rounder)lv_display_add_event_cb(display,rounder_cb,LV_EVENT_INVALIDATE_AREA,nullptr);
 if(c.wait)lv_display_set_flush_wait_cb(display,wait_cb);
 if(c.touch){
  pointer=lv_indev_create();
  if(!pointer){lv_display_delete(display);display=nullptr;lv_deinit();return false;}
  lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
  lv_indev_set_display(pointer,display);
  lv_indev_set_read_cb(pointer,touch_cb);
  lv_indev_set_long_press_time(pointer,550);
  lv_indev_set_scroll_limit(pointer,10);
 }
 rio_app_init_profile(c.demo,c.profile==RIO_PROFILE_WAVESHARE_146?RIO_PROFILE_WAVESHARE_146:RIO_PROFILE_REFERENCE);
 rio_app_set_service(c.service,c.service_ctx,c.service_connected);
 stats.initialized=true;apply_audio();
 return true;
}
bool rio_device_poll(uint32_t elapsed_ms) {
 if(elapsed_ms>limit)return false;return poll_elapsed(elapsed_ms,elapsed_ms);
}
bool rio_device_reconcile_elapsed(uint32_t elapsed_ms){
 if(!stats.initialized||polling)return false;
 if(elapsed_ms<=limit)return poll_elapsed(elapsed_ms,elapsed_ms);
 // A finger down before a scheduling discontinuity is no longer proof of
 // the same intentional gesture. Suppress that contact until a true release.
 if(pointer&&touch_down){lv_indev_wait_release(pointer);touch_blocked=true;touch_down=false;}
 return poll_elapsed(elapsed_ms,limit);
}
void rio_device_set_service(RioServiceHook hook,void* ctx,bool connected) {
 if(!stats.initialized||polling)return;
 rio_app_set_service(hook,ctx,connected);
}
RioDeviceStats rio_device_stats(void) {return stats;}
}
