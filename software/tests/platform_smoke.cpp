#include "rio_host.h"
#include <iostream>
#include <cstdlib>
#include <string>
static int clicks=0,longs=0,releases=0;
static void evt(lv_event_t* e) {
  switch(lv_event_get_code(e)){
    case LV_EVENT_CLICKED:++clicks;break;
    case LV_EVENT_LONG_PRESSED:++longs;break;
    case LV_EVENT_RELEASED:++releases;break;
    default:break;
  }
}
#define REQUIRE(x) do{if(!(x)){std::cerr<<"FAIL "<<#x<<'\n'; return 1;}}while(0)
int main(int argc,char** argv){
  using namespace rio_host;
  REQUIRE(init());
  lv_obj_t* root=lv_screen_active();
  lv_obj_set_style_bg_color(root,lv_color_hex(0x000000),0);
  lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
  lv_obj_t* b=lv_button_create(root);
  lv_obj_set_size(b,120,80);lv_obj_center(b);
  lv_obj_set_style_bg_color(b,lv_color_hex(0xf0a030),0);
  lv_obj_set_style_radius(b,14,0);
  lv_obj_add_event_cb(b,evt,LV_EVENT_ALL,nullptr);
  advance(100);refresh();
  REQUIRE(flush_count()>0 && flushed_pixels()>=RIO_W*RIO_H);
  const uint16_t center=framebuffer()[233*RIO_W+233];
  REQUIRE(center!=0 && framebuffer()[0]==0);
  REQUIRE(tick_ms()==100);
  tap(233,233);REQUIRE(clicks==1 && releases==1 && longs==0);
  hold(233,233,650);REQUIRE(longs==1 && releases==2);
  tap(25,25);REQUIRE(releases==2);
  REQUIRE(snapshot(argc>1?argv[1]:"platform-smoke.png"));
  std::cout<<"PASS actual LVGL "<<LVGL_VERSION_MAJOR<<"."<<LVGL_VERSION_MINOR<<"."<<LVGL_VERSION_PATCH
           <<" RGB565 center="<<center<<" flushes="<<flush_count()<<" pixels="<<flushed_pixels()
           <<" tap="<<clicks<<" long="<<longs<<" release="<<releases<<'\n';
  shutdown();return 0;
}
