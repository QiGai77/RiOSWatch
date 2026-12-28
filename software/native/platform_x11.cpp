// Optional local GUI. The window shows only the actual LVGL RGB565 flush
// framebuffer, and forwards mouse / keyboard input into the same app.
#include "rio_host.h"
#include "rio_app.h"
#include "rio_host_time.h"
#include "rio_fitness_store.h"
#include "rio_svg_host_assets.h"
#ifdef RIO_ENABLE_GATEWAY
#include "rio_gateway_host.h"
#include <memory>
#endif
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <chrono>
#include <thread>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <string>
#include <stdexcept>
#include <algorithm>
#include <cstdint>
namespace {
#ifdef RIO_ENABLE_GATEWAY
std::unique_ptr<RioGatewayHost> gateway;
void gateway_tick(uint32_t ms){if(gateway)gateway->pump();rio_app_tick(ms);}
#else
void gateway_tick(uint32_t ms){rio_app_tick(ms);}
#endif
struct WindowHost {
 Display *d=nullptr; Window w=0; GC gc=nullptr; XImage *img=nullptr; Atom wm_delete=0;
 bool running=true,mouse=false,talk=false;
 int x=233,y=233;uint64_t presented=0;
 ~WindowHost(){if(img)XDestroyImage(img);if(gc&&d)XFreeGC(d,gc);if(w&&d)XDestroyWindow(d,w);if(d)XCloseDisplay(d);}
 bool open(bool demo){
  d=XOpenDisplay(nullptr);if(!d)return false;
  int n=DefaultScreen(d);auto visual=DefaultVisual(d,n);int dep=DefaultDepth(d,n);
  w=XCreateSimpleWindow(d,RootWindow(d,n),0,0,RIO_W,RIO_H,0,BlackPixel(d,n),BlackPixel(d,n));
  if(!w)return false;
  XStoreName(d,w,demo?"RiOS Watch - native LVGL demo":"RiOS Watch - native LVGL");
  XSizeHints hints{};hints.flags=PMinSize|PMaxSize;hints.min_width=hints.max_width=RIO_W;hints.min_height=hints.max_height=RIO_H;XSetWMNormalHints(d,w,&hints);
  XSelectInput(d,w,ExposureMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask|KeyPressMask|KeyReleaseMask|StructureNotifyMask|FocusChangeMask);
  wm_delete=XInternAtom(d,"WM_DELETE_WINDOW",False);XSetWMProtocols(d,w,&wm_delete,1);
  gc=XCreateGC(d,w,0,nullptr);if(!gc)return false;
  img=XCreateImage(d,visual,dep,ZPixmap,0,nullptr,RIO_W,RIO_H,32,0);if(!img)return false;
  img->data=static_cast<char*>(std::calloc(size_t(img->bytes_per_line),RIO_H));if(!img->data)return false;
  XMapWindow(d,w);XFlush(d);return true;
 }
 static unsigned long channel(unsigned v,unsigned max,unsigned long mask) {
  if(!mask)return 0;unsigned s=0;while(((mask>>s)&1ul)==0)++s;
  unsigned long range=mask>>s;
  return (((v*range+max/2)/max)<<s)&mask;
 }
 void present(bool force=false){
  auto count=rio_host::flush_count();if(!force&&count==presented)return;
  if(count!=presented){
   const auto* data=rio_host::framebuffer();
   for(int j=0;j<RIO_H;++j)for(int i=0;i<RIO_W;++i){
    uint16_t p=data[j*RIO_W+i];
    unsigned long pixel=channel((p>>11)&31,31,img->red_mask)|channel((p>>5)&63,63,img->green_mask)|channel(p&31,31,img->blue_mask);
    XPutPixel(img,i,j,pixel);
   }
   presented=count;
  }
  XPutImage(d,w,gc,img,0,0,0,0,RIO_W,RIO_H);XFlush(d);
 }
 void release(){if(mouse){mouse=false;rio_host::set_pointer(x,y,false);}if(talk){talk=false;rio_app_input_talk(false);}}
 void key(XKeyEvent e,bool pressed) {
  if(!pressed&&XPending(d)){XEvent q;XPeekEvent(d,&q);if(q.type==KeyPress&&q.xkey.keycode==e.keycode&&q.xkey.time==e.time){XNextEvent(d,&q);return;}}
  auto k=XLookupKeysym(&e,0);
  if(k==XK_space){if(pressed&&!talk){talk=true;rio_app_input_talk(true);}else if(!pressed&&talk){talk=false;rio_app_input_talk(false);}return;}
  if(!pressed)return;
  if(k==XK_Escape){running=false;return;}
  if(k==XK_Return)rio_app_input_crown_click();
  else if(k==XK_Left||k==XK_Up)rio_app_input_crown_turn(-1);
  else if(k==XK_Right||k==XK_Down)rio_app_input_crown_turn(1);
  else if(k==XK_plus||k==XK_equal||k==XK_KP_Add)rio_app_input_plus();
  else if(k==XK_minus||k==XK_KP_Subtract)rio_app_input_minus();
 }
 void events(){while(XPending(d)){
  XEvent e;XNextEvent(d,&e);
  switch(e.type){
   case ClientMessage: if(static_cast<Atom>(e.xclient.data.l[0])==wm_delete)running=false;break;
   case DestroyNotify: w=0;running=false;break;
   case FocusOut:release();break;
   case Expose:present(true);break;
   case ButtonPress:if(e.xbutton.button==Button1){mouse=true;x=e.xbutton.x;y=e.xbutton.y;rio_host::set_pointer(x,y,true);}break;
   case ButtonRelease:if(e.xbutton.button==Button1){mouse=false;x=e.xbutton.x;y=e.xbutton.y;rio_host::set_pointer(x,y,false);}break;
   case MotionNotify:x=e.xmotion.x;y=e.xmotion.y;rio_host::set_pointer(x,y,mouse);break;
   case KeyPress:key(e.xkey,true);break;
   case KeyRelease:key(e.xkey,false);break;
  }
 }}
};
}
int main(int argc,char**argv){
 bool demo=false,legacy_ui=false;std::string smoke,settings_path,gateway_endpoint,fitness_path,svg_asset_path;
 for(int i=1;i<argc;++i){std::string a=argv[i];if(a=="--demo")demo=true;else if(a=="--smoke"&&i+1<argc)smoke=argv[++i];else if(a=="--settings"&&i+1<argc)settings_path=argv[++i];else if(a=="--fitness-file"&&i+1<argc)fitness_path=argv[++i];else if(a=="--svg-assets"&&i+1<argc)svg_asset_path=argv[++i];else if(a=="--legacy-ui")legacy_ui=true;
#ifdef RIO_ENABLE_GATEWAY
 else if(a=="--gateway"&&i+1<argc)gateway_endpoint=argv[++i];
#endif
 else{std::cerr<<"rios_watch_x11 [--demo] [--smoke screenshot.png] [--settings path] [--fitness-file owner-path]";return 2;}}
 if(!rio_host::init()){std::cerr<<"LVGL init failed";return 1;}
 rio_host_assets::Pack svg;bool new_ui=false;try{new_ui=svg.open(svg_asset_path,legacy_ui);}catch(const std::exception&e){std::cerr<<e.what()<<std::endl;rio_host::shutdown();return 2;}
 rio_app_init(demo);
#ifdef RIO_ENABLE_GATEWAY
 if(!gateway_endpoint.empty()){
   const char* token=std::getenv("RIO_GATEWAY_TOKEN");
   if(demo||!token){std::cerr<<"Gateway requires normal mode and RIO_GATEWAY_TOKEN";rio_host::shutdown();return 2;}
   try{gateway=std::make_unique<RioGatewayHost>(gateway_endpoint,token);(void)gateway->sync();}
   catch(const std::exception&){std::cerr<<"Gateway configuration invalid";rio_host::shutdown();return 2;}
 }
#endif
 if(!demo)rio_host_time::sync_system_clock();rio_host_time::SettingsStore settings(settings_path);rio_host_time::FitnessStore fitness(fitness_path);
 try{if(!fitness_path.empty()&&fitness_path==settings_path)throw std::runtime_error("fitness and settings files must differ");settings.load();fitness.load();}catch(const std::exception&e){std::cerr<<e.what()<<std::endl;rio_host::shutdown();return 1;}
 rio_host::advance(300,gateway_tick);rio_host::refresh();
 {
  WindowHost host;if(!host.open(demo)){std::cerr<<"X11 display unavailable; use headless rios_watch";rio_host::shutdown();return 1;}
  host.present(true);
  if(!smoke.empty()){
   // Automated regression: real X11 window painted from the native LVGL buffer.
   // Input simulated via LVGL pointer to avoid touching other apps on the desktop.
   for(int i=0;i<15&&host.running;++i){host.events();rio_host::advance(16,gateway_tick);host.present();std::this_thread::sleep_for(std::chrono::milliseconds(16));}
   if(!host.presented||!rio_host::snapshot(smoke)){rio_host::shutdown();return 1;}
   // Send synthetic pointer events ONLY to our own X11 test window and verify
   // that its real event adapter forwards them to the native LVGL app.
   auto click=[&](int type){
    XEvent e{};e.xbutton.type=type;e.xbutton.display=host.d;e.xbutton.window=host.w;
    e.xbutton.root=DefaultRootWindow(host.d);e.xbutton.same_screen=True;e.xbutton.button=Button1;
    e.xbutton.x=new_ui?148:182;e.xbutton.y=new_ui?388:430;e.xbutton.state=type==ButtonRelease?Button1Mask:0;
    XSendEvent(host.d,host.w,False,type==ButtonPress?ButtonPressMask:ButtonReleaseMask,&e);XSync(host.d,False);
    host.events();rio_host::advance(80,gateway_tick);host.present();
   };
   click(ButtonPress);click(ButtonRelease);rio_host::advance(120,gateway_tick);host.present();
   if(rio_app_model()->page!=RIO_TASKS){std::cerr<<"X11 click did not reach Tasks"<<std::endl;rio_host::shutdown();return 1;}
   std::cout<<"PASS X11 live window painted and own-window click reached Tasks, RGB565 flushes="<<host.presented<<std::endl;
  } else {
   auto prior=std::chrono::steady_clock::now();
   while(host.running){
    host.events();auto now=std::chrono::steady_clock::now();auto dt=std::chrono::duration_cast<std::chrono::milliseconds>(now-prior).count();
    if(dt>=1){prior=now;if(dt>50)rio_app_tick(uint32_t(std::min<int64_t>(dt-50,UINT32_MAX)));rio_host::advance(uint32_t(std::min<int64_t>(dt,50)),gateway_tick);host.present();try{fitness.sync();}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;}}
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
   }
   host.release();rio_host::advance(30,gateway_tick);
  }
 }
 try{settings.sync();fitness.sync();}catch(const std::exception&e){std::cerr<<e.what()<<std::endl;rio_host::shutdown();return 1;}
 #ifdef RIO_ENABLE_GATEWAY
 gateway.reset();
#endif
 rio_host::shutdown();return 0;
}
