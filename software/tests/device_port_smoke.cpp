#include "rio_device_port.h"
#include "../device/boards/waveshare_146/bsp/rio_waveshare_touch.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdint.h>

namespace {
constexpr uint32_t bytes = LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565);
alignas(32) uint8_t a[bytes],b[bytes];
struct Fake {
 bool async=false,fail_start=false,fail_wait=false;
 const uint8_t* held=nullptr;
 uint32_t stride=0,width=0,height=0,hash=0,starts=0,waits=0,volume_calls=0,touch_calls=0;
 uint8_t volume=255;bool muted=false,down=false,invalid_touch=false;
 int32_t tx=233,ty=233;unsigned hdp_length=0;
};
#define CHECK(cond) do{if(!(cond)){std::fprintf(stderr,"FAIL: %s:%d %s\n",__FILE__,__LINE__,#cond);std::exit(1);}}while(0)
uint32_t hash(const uint8_t* p,uint32_t stride,uint32_t row,uint32_t h){
 uint32_t x=2166136261U;for(uint32_t y=0;y<h;++y)for(uint32_t i=0;i<row;++i)x=(x^p[y*stride+i])*16777619U;
 return x;
}
bool start(int32_t x1,int32_t y1,int32_t x2,int32_t y2,const uint8_t* p,uint32_t stride,void* ctx) {
 auto& f=*static_cast<Fake*>(ctx);CHECK(!f.held);
 CHECK(x1>=0&&y1>=0&&x2<RIO_W&&y2<RIO_H&&x2>=x1&&y2>=y1);
 uint32_t row=uint32_t(x2-x1+1)*2,h=uint32_t(y2-y1+1);
 CHECK(stride>=row&&stride*h<=bytes);
 auto base=reinterpret_cast<uintptr_t>(p);auto aa=reinterpret_cast<uintptr_t>(a),bb=reinterpret_cast<uintptr_t>(b);
 CHECK((base>=aa&&base+stride*h<=aa+bytes)||(base>=bb&&base+stride*h<=bb+bytes));
 ++f.starts;
 if(f.fail_start){f.fail_start=false;return false;}
 f.hash=hash(p,stride,row,h);
 if(f.async){f.held=p;f.stride=stride;f.width=row;f.height=h;}
 return true;
}
bool wait_done(void* ctx){
 auto& f=*static_cast<Fake*>(ctx);CHECK(f.held);
 CHECK(hash(f.held,f.stride,f.width,f.height)==f.hash);
 f.held=nullptr;++f.waits;
 if(f.fail_wait){f.fail_wait=false;return false;}
 return true;
}
bool touch(int32_t* x,int32_t* y,bool* down,void* ctx){
 auto& f=*static_cast<Fake*>(ctx);++f.touch_calls;*x=f.tx;*y=f.ty;*down=f.down;
 if(f.hdp_length){
  uint8_t raw[64]{};raw[4]=1;raw[5]=uint8_t(f.tx);raw[6]=uint8_t(f.ty);raw[7]=uint8_t(((f.tx>>8)<<4)|(f.ty>>8));raw[8]=f.down?1:0;
  auto sample=rio_ws146::decode_touch_report(1,raw,f.hdp_length);
  if(sample.report==rio_ws146::TouchReport::Fault)return false;
  *down=sample.report==rio_ws146::TouchReport::Contact;if(*down){*x=sample.x;*y=sample.y;}
 }
 return !f.invalid_touch;
}
void volume(uint8_t v,bool mute,void* ctx){
 auto& f=*static_cast<Fake*>(ctx);++f.volume_calls;f.volume=v;f.muted=mute;
}
void poll_n(unsigned times){for(unsigned i=0;i<times;++i)CHECK(rio_device_poll(10));}
struct TouchEvents {unsigned pressed=0,clicked=0,lost=0;};
void touch_event(lv_event_t* e){
 auto& count=*static_cast<TouchEvents*>(lv_event_get_user_data(e));
 switch(lv_event_get_code(e)){
 case LV_EVENT_PRESSED:++count.pressed;break;
 case LV_EVENT_CLICKED:++count.clicked;break;
 case LV_EVENT_PRESS_LOST:++count.lost;break;
 default:break;
 }
}
}
int main(int argc,char** argv){
 Fake fake;fake.async=argc>1&&std::strcmp(argv[1],"async")==0;
 CHECK(!rio_device_poll(10));CHECK(!rio_device_init(nullptr));
 CHECK(rio_device_buffer_bytes(0)==0&&rio_device_buffer_bytes(467)==0);
 CHECK(rio_device_buffer_bytes(20)==bytes);
 RioDeviceConfig cfg{};
 cfg.draw_a=a;cfg.draw_b=a;cfg.draw_bytes_each=bytes;
 cfg.flush=start;cfg.wait=fake.async?wait_done:nullptr;cfg.touch=touch;cfg.volume=volume;cfg.driver_ctx=&fake;
 CHECK(!rio_device_init(&cfg));cfg.draw_b=b;cfg.draw_bytes_each=16;CHECK(!rio_device_init(&cfg));cfg.draw_bytes_each=bytes;
 CHECK(rio_device_init(&cfg));CHECK(!rio_device_init(&cfg));
 CHECK(!rio_app_model()->demo&&!rio_app_model()->online);CHECK(fake.volume_calls==1&&fake.volume==50);
 poll_n(20);auto stats=rio_device_stats();
 CHECK(stats.initialized&&stats.completed_flushes>1&&!stats.transfer_pending&&!fake.held);
 CHECK(fake.touch_calls>0);
 // No external-service connection or device action. Render failure is counted,
 // and software recovers without leaving DMA-owned buffers in use.
 if(fake.async)fake.fail_wait=true;else fake.fail_start=true;
 lv_obj_invalidate(lv_screen_active());poll_n(10);
 CHECK(rio_device_stats().failed_flushes==1&&!rio_device_stats().transfer_pending&&!fake.held);
 lv_obj_invalidate(lv_screen_active());poll_n(10);
 CHECK(rio_device_stats().completed_flushes>stats.completed_flushes);
 // Offline ordinary app hardware volume still receives a local callback.
 rio_app_dispatch(RIO_ACT_APPS,0,nullptr);poll_n(10);
 auto calls=fake.volume_calls;auto focus=rio_app_model()->app_focus;
 rio_app_input_plus();poll_n(4);CHECK(fake.volume==50&&fake.volume_calls==calls);
 CHECK(rio_app_model()->app_focus!=focus);
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_CLOCK,nullptr);poll_n(10);
 CHECK(rio_app_model()->page==RIO_APP_DETAIL);
 rio_app_input_plus();poll_n(4);CHECK(fake.volume==60&&fake.volume_calls>=2);
 rio_app_dispatch(RIO_ACT_APPS,0,nullptr);poll_n(10);
 // A failed read and out-of-bounds pointer cannot create a press event.
 fake.down=true;fake.invalid_touch=true;poll_n(80);fake.invalid_touch=false;fake.tx=10000;poll_n(80);
 CHECK(rio_app_model()->page==RIO_APPS);
 // A bus error during an actual press must not be interpreted as a click.
 // Overlay a real LVGL target; a reappearing held finger cannot start again.
 TouchEvents ev{};auto* hit=lv_button_create(lv_layer_top());
 lv_obj_set_pos(hit,120,120);lv_obj_set_size(hit,180,180);
 lv_obj_add_event_cb(hit,touch_event,LV_EVENT_ALL,&ev);
 fake.tx=200;fake.ty=200;fake.down=true;poll_n(10);CHECK(ev.pressed==0);
 fake.down=false;poll_n(10);fake.down=true;poll_n(10);CHECK(ev.pressed==1);
 fake.invalid_touch=true;poll_n(10);CHECK(ev.clicked==0&&ev.lost==1);
 fake.invalid_touch=false;poll_n(10);CHECK(ev.pressed==1&&ev.clicked==0);
 fake.down=false;poll_n(10);CHECK(ev.clicked==0);
 // Bad coordinates while held have the same fail-closed behaviour.
 fake.down=true;poll_n(10);CHECK(ev.pressed==2);fake.tx=9999;poll_n(10);
 CHECK(ev.clicked==0&&ev.lost==2);fake.tx=200;poll_n(10);CHECK(ev.pressed==2);
 fake.down=false;poll_n(10);CHECK(ev.clicked==0);
 fake.down=true;poll_n(10);fake.down=false;poll_n(10);
 CHECK(ev.pressed==3&&ev.clicked==1);
 fake.down=true;poll_n(10);CHECK(ev.pressed==4);CHECK(rio_device_reconcile_elapsed(61000));fake.down=false;poll_n(10);CHECK(ev.clicked==1);
 fake.down=true;poll_n(10);fake.down=false;poll_n(10);CHECK(ev.clicked==2);
 // The Waveshare BSP decoder is used in the real LVGL input path:
 // no synthetic click when a held touch receives an invalid point length.
 fake.hdp_length=10;fake.down=true;poll_n(10);auto prior_lost=ev.lost;
 fake.hdp_length=7;poll_n(10);CHECK(ev.clicked==2&&ev.lost==prior_lost+1);
 fake.hdp_length=10;poll_n(10);CHECK(ev.clicked==2);
 fake.down=false;poll_n(10);CHECK(ev.clicked==2);
 fake.down=true;poll_n(10);fake.down=false;poll_n(10);CHECK(ev.clicked==3);
 fake.hdp_length=0;lv_obj_delete(hit);
 CHECK(!rio_device_poll(60001));
 // A known long monotonic gap reaches the actual active countdown instead
 // of being discarded or charged to a timer started at its end.
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_TIMER,nullptr);poll_n(4);auto timer_cmd=[](unsigned op){rio_app_dispatch(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_TIMER)<<16)|op,nullptr);};
 timer_cmd(2);CHECK(rio_device_poll(0));timer_cmd(1);CHECK(rio_device_poll(0));CHECK(rio_app_model()->timer_seconds==300);
 CHECK(rio_device_reconcile_elapsed(61000));CHECK(rio_app_model()->timer_seconds==239);
 timer_cmd(2);CHECK(rio_device_poll(0));timer_cmd(1);CHECK(rio_device_reconcile_elapsed(61000));CHECK(rio_app_model()->timer_seconds==300);
 stats=rio_device_stats();
 CHECK(!stats.transfer_pending&&!fake.held);
 std::printf("PASS %s: %u accepted/completed, %u failures, %u starts, %u waits, %u touch reads\n",
  fake.async?"async":"sync",stats.completed_flushes,stats.failed_flushes,fake.starts,fake.waits,fake.touch_calls);
}
