#include "rio_svg_bridge.h"
#include "rio_host.h"
#include "../../device/boards/waveshare_146/bsp/rio_waveshare_scale.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <vector>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <string_view>

namespace rio_host {
namespace {
constexpr size_t kPixels=RIO_W*RIO_H;
alignas(64) std::array<uint16_t,kPixels> fb{};
alignas(64) std::array<uint16_t,RIO_W*40> draw{};
lv_display_t* display=nullptr;
lv_indev_t* pointer=nullptr;
int px=RIO_W/2,py=RIO_H/2;
bool down=false;
uint64_t flushes=0, pixels=0;
uint32_t elapsed=0;

void flush_cb(lv_display_t* d,const lv_area_t* a,uint8_t* map) {
  if(!a || !map || a->x1<0 || a->y1<0 || a->x2>=RIO_W || a->y2>=RIO_H || a->x2<a->x1 || a->y2<a->y1)
    std::abort();
  const size_t w=static_cast<size_t>(a->x2-a->x1+1), h=static_cast<size_t>(a->y2-a->y1+1);
  const size_t stride=lv_draw_buf_width_to_stride(static_cast<uint32_t>(w),LV_COLOR_FORMAT_RGB565);
  for(size_t row=0;row<h;++row) {
    std::memcpy(fb.data()+(static_cast<size_t>(a->y1)+row)*RIO_W+static_cast<size_t>(a->x1),map+row*stride,w*2u);
  }
  ++flushes;pixels+=w*h;
  lv_display_flush_ready(d);
}
void read_cb(lv_indev_t*,lv_indev_data_t* data) {
  data->point.x=px;data->point.y=py;
  data->state=down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
  data->continue_reading=false;
}
uint32_t crc32(const uint8_t* p,size_t n) {
  uint32_t crc=0xffffffffu;
  for(size_t j=0;j<n;++j){crc^=p[j];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^(0xedb88320u&uint32_t(-(crc&1u)));}
  return ~crc;
}
void put_u32(std::vector<uint8_t>& out,uint32_t n) {
  out.push_back(uint8_t(n>>24));out.push_back(uint8_t(n>>16));out.push_back(uint8_t(n>>8));out.push_back(uint8_t(n));
}
void chunk(std::vector<uint8_t>& png,const char (&type)[5],const std::vector<uint8_t>& data) {
  put_u32(png,uint32_t(data.size()));size_t start=png.size();
  png.insert(png.end(),type,type+4);png.insert(png.end(),data.begin(),data.end());
  put_u32(png,crc32(png.data()+start,png.size()-start));
}
void rgb(uint16_t p,uint8_t* out) {
  unsigned r=(p>>11)&31,g=(p>>5)&63,b=p&31;
  out[0]=uint8_t((r<<3)|(r>>2));out[1]=uint8_t((g<<2)|(g>>4));out[2]=uint8_t((b<<3)|(b>>2));
}
// PNG RGB8, zlib stored blocks. No dependency on SDL/libpng/FFmpeg.
// Screenshot bytes come only from the real LVGL flush buffer.
uint16_t pixel_at(int x,int y,bool panel){
  if(!panel)return fb[y*RIO_W+x];
  // SPD2010 board sampling; the real circular panel has no visible corners.
  if(!rio_ws146::inside_panel(x,y))return 0;
  return fb[rio_ws146::sample(y)*RIO_W+rio_ws146::sample(x)];
}
std::vector<uint8_t> png_bytes(bool panel) {
  const int w=panel?rio_ws146::physical:RIO_W,h=panel?rio_ws146::physical:RIO_H;
  std::vector<uint8_t> scan(h*(w*3+1));
  for(int y=0;y<h;++y)for(int x=0;x<w;++x)rgb(pixel_at(x,y,panel),&scan[y*(w*3+1)+1+x*3]);
  uint32_t ad_a=1,ad_b=0;
  for(uint8_t b:scan){ad_a=(ad_a+b)%65521u;ad_b=(ad_b+ad_a)%65521u;}
  std::vector<uint8_t> z{0x78,0x01};
  for(size_t i=0;i<scan.size();) {
    size_t n=std::min<size_t>(65535,scan.size()-i);
    z.push_back(i+n==scan.size()?0x01:0x00);
    uint16_t len=uint16_t(n), inv=uint16_t(~len);
    z.push_back(uint8_t(len));z.push_back(uint8_t(len>>8));z.push_back(uint8_t(inv));z.push_back(uint8_t(inv>>8));
    z.insert(z.end(),scan.begin()+i,scan.begin()+i+n);i+=n;
  }
  put_u32(z,(ad_b<<16)|ad_a);
  std::vector<uint8_t> png{137,80,78,71,13,10,26,10},ihdr;
  put_u32(ihdr,w);put_u32(ihdr,h);ihdr.insert(ihdr.end(),{8,2,0,0,0});
  chunk(png,"IHDR",ihdr);chunk(png,"IDAT",z);chunk(png,"IEND",{});
  return png;
}
}
bool init() {
  if(display) return false;
  fb.fill(0);draw.fill(0);elapsed=0;flushes=pixels=0;px=RIO_W/2;py=RIO_H/2;down=false;
  lv_init();
  display=lv_display_create(RIO_W,RIO_H);
  if(!display)return false;
  lv_display_set_default(display);
  lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display,draw.data(),nullptr,uint32_t(draw.size()*sizeof(uint16_t)),LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display,flush_cb);
  pointer=lv_indev_create();
  if(!pointer)return false;
  lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
  lv_indev_set_display(pointer,display);
  lv_indev_set_read_cb(pointer,read_cb);
  lv_indev_set_long_press_time(pointer,400);
  lv_indev_set_scroll_limit(pointer,10);
  return true;
}
void shutdown() {
  if(pointer){lv_indev_delete(pointer);pointer=nullptr;}
  if(display){lv_display_delete(display);display=nullptr;}
  lv_deinit();
}
void advance(uint32_t ms,TickCallback callback) {
  for(uint32_t left=ms;left;){
    uint32_t step=std::min<uint32_t>(left,5);
    elapsed+=step;lv_tick_inc(step);lv_timer_handler();
    if(callback)callback(step);
    left-=step;
  }
}
void set_pointer(int x,int y,bool pressed) {px=std::clamp(x,0,RIO_W-1);py=std::clamp(y,0,RIO_H-1);down=pressed;}
void hold(int x,int y,uint32_t ms,TickCallback cb) {
  set_pointer(x,y,false);advance(25,cb);
  set_pointer(x,y,true);advance(std::max<uint32_t>(40,ms),cb);
  set_pointer(x,y,false);advance(40,cb);
}
void tap(int x,int y,TickCallback cb){hold(x,y,60,cb);}
void swipe(int x1,int y1,int x2,int y2,uint32_t ms,TickCallback cb) {
  set_pointer(x1,y1,false);advance(25,cb);
  set_pointer(x1,y1,true);advance(25,cb);
  uint32_t steps=std::max<uint32_t>(1,ms/10);
  for(uint32_t i=1;i<=steps;++i){
    int x=x1+int((int64_t(x2-x1)*i)/steps),y=y1+int((int64_t(y2-y1)*i)/steps);
    set_pointer(x,y,true);advance(10,cb);
  }
  set_pointer(x2,y2,false);advance(40,cb);
}
void refresh(){if(display)lv_refr_now(display);}
bool snapshot(const std::string& path,bool panel) {
  refresh();
  if(!flushes)return false;
  std::filesystem::path f(path);
  if(f.has_parent_path())std::filesystem::create_directories(f.parent_path());
  std::ofstream s(f,std::ios::binary);
  if(!s)return false;
  if(f.extension()==".ppm"){
    const int w=panel?rio_ws146::physical:RIO_W,h=panel?rio_ws146::physical:RIO_H;
    s<<"P6\n"<<w<<" "<<h<<"\n255\n";
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){uint8_t pix[3];rgb(pixel_at(x,y,panel),pix);s.write(reinterpret_cast<const char*>(pix),3);}
  } else if(f.extension()==".png"){
    auto bytes=png_bytes(panel);s.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
  }else return false;
  return bool(s);
}
const uint16_t* framebuffer(){return fb.data();}
size_t framebuffer_pixels(){return fb.size();}
uint64_t flush_count(){return flushes;}
uint64_t flushed_pixels(){return pixels;}
uint32_t tick_ms(){return elapsed;}
} // namespace rio_host

#ifndef RIO_PLATFORM_ONLY
// Real app integration is built below after the shared app contract exists.
#include "rio_app.h"
#include "rio_documents.h"
#include "rio_miniapps.h"
#ifdef RIO_ENABLE_MINI_APPS
#include "rio_miniapps_host.h"
#endif
#ifdef RIO_ENABLE_GATEWAY
#include "rio_gateway_host.h"
#include <cstdlib>
#endif
#include "../native/rio_host_time.h"
#include "../native/rio_svg_host_assets.h"
#include "../native/rio_fitness_store.h"

namespace {
using namespace rio_host;
static bool panel_pixels=false;
int input_coord(int p){if(!panel_pixels)return p;if(p<0||p>=rio_ws146::physical)throw std::runtime_error("physical touch out of range");return rio_ws146::touch_coord(p);}
void validate_touch(int x,int y){if(panel_pixels&&!rio_ws146::inside_panel(x,y))throw std::runtime_error("touch outside circular panel");}
static constexpr const char* pages[]={"HOME","TASKS","APPS","APP_DETAIL","ATTACHMENTS","MUSIC","APPROVAL_DETAIL"};
static constexpr const char* states[]={"IDLE","LISTENING","THINKING","SPEAKING","SEARCH","CODE","DOCUMENT","COMPUTER","PHONE","REMINDER","PLAYING","DONE","APPROVAL","OFFLINE"};
static constexpr const char* apps[]={"CLOCK","WEATHER","CALENDAR","ALARM","TIMER","STOPWATCH","MUSIC","SETTINGS","BATTERY","WORLD_CLOCK","NOTIFICATIONS","LEVEL","NOISE","CAMERA","ABOUT","CALCULATOR","FLASHLIGHT","CONTROLS","HEALTH","FILES","WORKOUT","HEALTH_HISTORY","MINI_APPS","PHONE","LOCAL_MUSIC","CONNECTORS","SKILLS","AUTOMATIONS"};
static constexpr const char* task_states[]={"RUNNING","PAUSED","WAITING","DONE","FAILED","CANCELLED"};
static constexpr const char* actions[]={"HOME","TASKS","APPS","DETAIL","SHOTS","FILES","SELECT_TASK","NEXT_TASK","PREV_TASK","CONTINUE","STOP","TALK_START","TALK_END","BACK","MUSIC","PLAY_PAUSE","TRACK_NEXT","TRACK_PREV","PLAYLIST","VOLUME_UP","VOLUME_DOWN","APP_ACTION","APPROVAL_VIEW","APPROVE","REJECT","OPEN_ATTACHMENT","NOTIFICATION_READ","TRACK_SELECT"};
template<size_t N> int index_of(const char*const(&list)[N],const std::string& s){
  for(size_t i=0;i<N;++i)if(s==list[i])return int(i);
  throw std::runtime_error("invalid name: "+s);
}
template<class T> T arg(std::istringstream& in){T x{};if(!(in>>x))throw std::runtime_error("missing/invalid argument");return x;}
std::string strarg(std::istringstream& in){std::string s;if(!(in>>std::quoted(s)))throw std::runtime_error("missing string");return s;}
uint32_t duration(std::istringstream& in){int64_t n=arg<int64_t>(in);if(n<0||n>300000)throw std::runtime_error("duration must be 0..300000 ms");return uint32_t(n);}
#ifdef RIO_ENABLE_GATEWAY
std::unique_ptr<RioGatewayHost> gateway;
void gateway_tick(uint32_t ms){if(gateway)gateway->pump();rio_app_tick(ms);}
#else
void gateway_tick(uint32_t ms){rio_app_tick(ms);}
#endif
void advance_app(uint32_t ms){advance(ms,gateway_tick);}

void assert_true(bool test,const std::string& message){if(!test)throw std::runtime_error("assertion failed: "+message);}
void state_log() {
  const auto*m=rio_app_model();
  std::cout<<"STATE "<<(m->page==RIO_MINI_APPS?"MINI_APPS":m->page==RIO_DOCUMENTS?"DOCUMENTS":m->page==RIO_TYPE?"TYPE":m->page==RIO_ISLAND_SETTINGS?"ISLAND_SETTINGS":m->page==RIO_AGENT_SETTINGS?"AGENT_SETTINGS":m->page==RIO_ONBOARDING?"ONBOARDING":pages[m->page])<<" "<<states[m->state]<<" app="<<(m->app==RIO_APP_MINI_APPS?"MINI_APPS":m->app==RIO_APP_PHONE?"PHONE":m->app==RIO_APP_FILES?"FILES":(unsigned(m->app)<sizeof(apps)/sizeof(*apps)?apps[m->app]:"OTHER"))<<" task="<<m->selected_task
           <<" tasks="<<int(m->task_count)<<" volume="<<int(m->volume)<<" demo="<<m->demo<<" online="<<m->online
           <<" chat_count="<<int(m->chat_count)<<" chat_busy="<<m->chat_busy<<" chat_last_role="<<int(m->chat_count?m->chat[m->chat_count-1].role:-1)<<" chat_last="<<std::quoted(m->chat_count?m->chat[m->chat_count-1].text:"")
           <<" timer="<<m->timer_seconds<<" stopwatch="<<m->stopwatch_seconds<<" speech="<<m->speech_active
           <<" time="<<m->time<<" civil="<<m->civil_time_valid<<" date="<<std::quoted(m->date)
           <<" alarm="<<m->alarm_ringing<<" timer_alarm="<<m->timer_ringing<<" alarm_enabled="<<m->alarm_enabled<<" alarm_minutes="<<m->alarm_minutes<<" muted="<<m->muted
           <<" flushes="<<flush_count()<<" tick="<<tick_ms()<<'\n';
}
int run_line(const std::string& line,bool demo){
  std::istringstream in(line);
  std::string op;if(!(in>>op)||op[0]=='#')return 0;
  if(op=="quit")return 1;
  if(op=="wait"){advance_app(duration(in));}
  else if(op=="panel-sample"){
    assert_true(panel_pixels,"virtual sensors require --panel-pixels");
    const auto mv=arg<int>(in);
    assert_true(mv>=0 && mv<=65535,"ADC input range");
    RioLocalSensors sample{};
    sample.valid=RIO_SENSOR_VOLTAGE | RIO_SENSOR_ACCEL;
    sample.battery_mv=static_cast<uint16_t>(mv);
    sample.accel_x_g=arg<float>(in);
    sample.accel_y_g=arg<float>(in);
    sample.accel_z_g=arg<float>(in);
    rio_app_set_local_sensors(&sample);
    advance_app(100);
  }
  else if(op=="assert-panel-sample"){
    assert_true(panel_pixels,"virtual sensors require --panel-pixels");
    const auto mv=arg<int>(in);
    const auto accel=arg<int>(in);
    const auto &sample=rio_app_model()->local_sensors;
    assert_true(((sample.valid & RIO_SENSOR_VOLTAGE) ? sample.battery_mv : 0)==mv,"battery voltage");
    assert_true(bool(sample.valid & RIO_SENSOR_ACCEL)==bool(accel),"local accelerometer");
    assert_true(!(sample.valid & RIO_SENSOR_BATTERY),"no synthetic percentage");
  }
  else if(op=="tap"){int x=arg<int>(in),y=arg<int>(in);validate_touch(x,y);tap(input_coord(x),input_coord(y),gateway_tick);advance_app(120);}
  else if(op=="hold"){int x=arg<int>(in),y=arg<int>(in);validate_touch(x,y);hold(input_coord(x),input_coord(y),duration(in),gateway_tick);advance_app(120);}
  else if(op=="swipe"){int x1=arg<int>(in),y1=arg<int>(in),x2=arg<int>(in),y2=arg<int>(in);validate_touch(x1,y1);validate_touch(x2,y2);swipe(input_coord(x1),input_coord(y1),input_coord(x2),input_coord(y2),duration(in),gateway_tick);advance_app(150);}
  else if(op=="snapshot"){auto f=strarg(in);if(!snapshot(f,panel_pixels))throw std::runtime_error("snapshot failed "+f);std::cout<<"SNAPSHOT "<<f<<" flushes="<<flush_count()<<'\n';}
  else if(op=="crown"){rio_app_input_crown_click();advance_app(120);}
  else if(op=="turn"){rio_app_input_crown_turn(arg<int>(in));advance_app(120);}
  else if(op=="plus"){rio_app_input_plus();advance_app(120);}
  else if(op=="minus"){rio_app_input_minus();advance_app(120);}
  else if(op=="talk"){std::string mode=arg<std::string>(in);if(mode!="down"&&mode!="up")throw std::runtime_error("talk down|up");rio_app_input_talk(mode=="down");advance_app(120);}
  else if(op=="dispatch"){
    std::string name=arg<std::string>(in);int a=name=="AGENT_SETTINGS"?int(RIO_ACT_AGENT_SETTINGS):name=="ONBOARDING"?int(RIO_ACT_OPEN_ONBOARDING):name=="ISLAND_CONTROL"?int(RIO_ACT_ISLAND_CONTROL):name=="TASK_RETRY_DRAFT"?int(RIO_ACT_TASK_RETRY_DRAFT):name=="ONBOARDING_PREF"?int(RIO_ACT_ONBOARDING_PREF):name=="ONBOARDING_DONE"?int(RIO_ACT_ONBOARDING_DONE):index_of(actions,name);uint32_t value=0;
    if(in>>std::ws&&!in.eof()){value=arg<uint32_t>(in);}
    rio_app_dispatch(RioAction(a),value,nullptr);advance_app(120);
  }
  else if(op=="profile-type"){
    auto value=strarg(in);
    auto find_editor=[](auto&& self,lv_obj_t* root)->lv_obj_t*{
      if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return nullptr;
      if(lv_obj_check_type(root,&lv_keyboard_class))return lv_keyboard_get_textarea(root);
      for(unsigned i=0;i<lv_obj_get_child_count(root);i++)if(auto* field=self(self,lv_obj_get_child(root,i)))return field;
      return nullptr;
    };
    auto* field=find_editor(find_editor,lv_screen_active());
    assert_true(field&&!lv_textarea_get_password_mode(field),"visible non-secret profile field");
    lv_textarea_set_text(field,value.c_str());advance_app(60);
  }
  else if(op=="chat-type"){auto text=strarg(in);rio_app_set_chat_draft(text.c_str());advance_app(60);}
  else if(op=="chat-send"){bool ok=rio_app_chat_send();advance_app(60);if(!ok&&!rio_app_model()->chat_busy){/* notice already recorded */}}
  else if(op=="assert-chat"){int count=arg<int>(in),busy=arg<int>(in);assert_true(int(rio_app_model()->chat_count)==count&&int(rio_app_model()->chat_busy)==busy,"chat count/busy");}
  else if(op=="assert-chat-draft"){auto text=strarg(in);assert_true(text==rio_app_model()->chat_draft,"chat draft");}
  else if(op=="assert-chat-last"){int role=arg<int>(in);std::string text=strarg(in);const auto&m=rio_app_model();assert_true(m->chat_count&&int(m->chat[m->chat_count-1].role)==role&&text==m->chat[m->chat_count-1].text,"chat last bubble");}
  else if(op=="demo-state"){
    if(!demo)throw std::runtime_error("demo-state requires --demo");
    int n=index_of(states,arg<std::string>(in));std::string status;
    if(in>>std::ws&&!in.eof())status=strarg(in);
    rio_app_feedback(RioState(n),status.c_str(),"",n==RIO_SPEAKING);advance_app(120);
  }
  else if(op=="demo-clock"){
    if(!demo)throw std::runtime_error("demo-clock requires --demo");
    auto time=strarg(in),date=strarg(in);rio_app_set_clock(time.c_str(),date.c_str());advance_app(100);
  }
  else if(op=="demo-utc"){
    if(!demo)throw std::runtime_error("demo-utc requires --demo");
    auto utc=arg<int64_t>(in);auto offset=arg<int>(in);
    assert_true(offset>=-840&&offset<=840&&rio_app_set_utc_time(utc,int16_t(offset)),"valid UTC/offset");advance_app(100);
  }
  else if(op=="demo-music"){
    if(!demo)throw std::runtime_error("demo-music requires --demo");
    auto track=strarg(in),artist=strarg(in);int playing=arg<int>(in);
    assert_true(playing==0||playing==1,"playing boolean");
    rio_app_set_music(track.c_str(),artist.c_str(),playing!=0);advance_app(100);
  }
  #ifdef RIO_ENABLE_GATEWAY
  else if(op=="gateway-sync"){if(!gateway||!gateway->sync())throw std::runtime_error("gateway sync unavailable");advance_app(50);}
  else if(op=="gateway-check"){if(gateway)gateway->sync();advance_app(50);}
  else if(op=="gateway-chat"){if(!gateway||!gateway->chat(strarg(in)))throw std::runtime_error("chat unavailable");advance_app(50);}
  else if(op=="gateway-chat-sync"){if(!gateway||!gateway->chat_sync())throw std::runtime_error("chat timeout");advance_app(50);}
  else if(op=="assert-online"){int v=arg<int>(in);assert_true(rio_app_model()->online==(v!=0),"gateway online");}
  else if(op=="assert-notice-wake"){auto n=arg<int>(in);assert_true(rio_app_take_notice_wake()==(n!=0),"one-shot online notice wake");}
  else if(op=="assert-offline-cues"){auto n=arg<unsigned>(in);assert_true(rio_app_model()->offline_cue_count==n,"cached generic offline cues");}
  else if(op=="assert-offline-alert"){auto n=arg<int>(in);assert_true(rio_app_model()->offline_ringing==(n!=0),"offline reminder alert");}
  else if(op=="assert-approval"){uint32_t id=arg<uint32_t>(in);const auto*m=rio_app_model();assert_true(id?(m->approval_valid&&m->approval.id==id):!m->approval_valid,"approval id");}
  else if(op=="assert-notifications"){auto n=arg<unsigned>(in);assert_true(rio_app_model()->watch_services.notification_count==n,"watch visible notifications");}
  else if(op=="assert-unread"){auto n=arg<unsigned>(in);assert_true(rio_app_model()->watch_services.unread==n,"watch unread notifications");}
  else if(op=="assert-connector"){auto i=arg<unsigned>(in);auto name=arg<std::string>(in);RioConnectorStatus state=RIO_CONNECTOR_UNKNOWN;assert_true(i<RIO_CONNECTOR_COUNT&&rio_connector_parse(name.c_str(),&state)&&rio_app_model()->watch_services.connectors[i]==state,"connector status "+name);}
  else if(op=="assert-skill"){auto name=arg<std::string>(in);const auto& s=rio_app_model()->watch_services.skills;bool found=false;for(unsigned i=0;i<s.count;i++)found|=name==s.aliases[i];assert_true(s.state==RIO_SKILLS_CONFIGURED&&found,"owner skill "+name);}
  else if(op=="assert-automations"){auto schedules=arg<unsigned>(in);auto hooks=arg<unsigned>(in);const auto& a=rio_app_model()->watch_services.automations;assert_true(a.available&&a.schedules==schedules&&a.hooks==hooks,"owner automation counts");}
  else if(op=="assert-tracks"){auto n=arg<unsigned>(in);assert_true(rio_app_model()->watch_services.playlist_count==n,"watch registered playlist");}
  else if(op=="assert-watch-battery"){int v=arg<int>(in);auto s=rio_app_model()->watch_services.battery_pct;assert_true(s.status==RIO_DATA_AVAILABLE&&s.value==v,"watch battery report");}
#endif
  else if(op=="state"){state_log();}
  else if(op=="assert-doc-summary"){auto n=arg<unsigned>(in);const auto d=rio_documents_status();assert_true(n?(d.summary&&d.summary_ready&&!d.waiting):!d.summary,"document summary state");}
  else if(op=="assert-doc-full"){auto on=arg<unsigned>(in);auto z=arg<unsigned>(in);auto d=rio_documents_status();assert_true(d.active&&d.document&&d.ready&&!d.waiting&&d.fullscreen==(on!=0)&&d.zoom==z&&(!on||d.viewport==466),"document fullscreen ready");}
  else if(op=="assert-mini-apps"){assert_true(rio_miniapps_count()==arg<unsigned>(in),"installed mini apps");}
  else if(op=="assert-mini-counter"){auto id=arg<std::string>(in);uint32_t got=0;auto want=arg<uint32_t>(in);assert_true(rio_miniapps_counter(id.c_str(),&got)&&got==want,"mini counter state");}
  else if(op=="assert-status"){auto expected=strarg(in);assert_true(expected==rio_app_model()->status,"status expected="+expected+" actual="+rio_app_model()->status);}
  else if(op=="assert-preview"){auto state=arg<unsigned>(in);assert_true(rio_app_preview_status()==state,"legacy preview state");}
  else if(op=="assert-doc-unready"){const auto d=rio_documents_status();assert_true(d.active&&d.document&&!d.ready&&!d.waiting&&!d.summary,"document preview unavailable");}
  else if(op=="assert-doc"){auto mode=arg<std::string>(in);auto page=arg<unsigned>(in);auto d=rio_documents_status();assert_true(d.active&&!d.waiting&&(mode=="document"?d.document&&d.ready:!d.document)&&d.page==page,"document view ready");}
  else if(op=="assert-calendar-widget"){
#if LV_USE_CALENDAR
    auto visible_calendar=[](auto&& self,lv_obj_t* root)->bool{
      if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return false;
      if(lv_obj_check_type(root,&lv_calendar_class))return true;
      for(uint32_t i=0;i<lv_obj_get_child_count(root);i++)if(self(self,lv_obj_get_child(root,i)))return true;
      return false;
    };
    assert_true(visible_calendar(visible_calendar,lv_screen_active()),"local calendar widget");
#else
    throw std::runtime_error("local calendar not enabled");
#endif
  }
  else if(op=="assert-page"){auto v=arg<std::string>(in);assert_true(rio_app_model()->page==(v=="MINI_APPS"?int(RIO_MINI_APPS):v=="DOCUMENTS"?int(RIO_DOCUMENTS):v=="TYPE"?int(RIO_TYPE):v=="ISLAND_SETTINGS"?int(RIO_ISLAND_SETTINGS):v=="AGENT_SETTINGS"?int(RIO_AGENT_SETTINGS):v=="ONBOARDING"?int(RIO_ONBOARDING):index_of(pages,v)),v);}
  else if(op=="assert-state"){auto v=arg<std::string>(in);assert_true(rio_app_model()->state==index_of(states,v),v);}
  else if(op=="assert-app"){auto v=arg<std::string>(in);assert_true(rio_app_model()->app==(v=="MINI_APPS"?int(RIO_APP_MINI_APPS):v=="PHONE"?int(RIO_APP_PHONE):v=="FILES"?int(RIO_APP_FILES):index_of(apps,v)),v);}
  else if(op=="assert-task"){auto id=arg<uint32_t>(in);assert_true(rio_app_model()->selected_task==id,"task "+std::to_string(id));}
  else if(op=="assert-task-unconfirmed"){uint32_t id=arg<uint32_t>(in);bool want=arg<int>(in)!=0;const auto*m=rio_app_model();bool found=false;for(unsigned k=0;k<m->task_count;k++)if(m->tasks[k].id==id){found=true;assert_true(m->tasks[k].outcome_unconfirmed==want,"task outcome unconfirmed");}assert_true(found,"task identity");}
  else if(op=="assert-task-state"){
    auto id=arg<uint32_t>(in);auto state=arg<std::string>(in);bool ok=false;
    const auto*m=rio_app_model();for(unsigned i=0;i<m->task_count;++i)if(m->tasks[i].id==id)
      ok=m->tasks[i].state==index_of(task_states,state);
    assert_true(ok,state+" task "+std::to_string(id));
  }
  else if(op=="assert-tasks"){int n=arg<int>(in);assert_true(rio_app_model()->task_count==n,"task count");}
  else if(op=="assert-profile"){auto s=rio_app_get_daily_settings();auto l=arg<unsigned>(in),n=arg<unsigned>(in),p=arg<unsigned>(in),t=arg<unsigned>(in),v=arg<unsigned>(in);assert_true(s.profile_configured&&s.language==l&&s.name_choice==n&&s.persona==p&&s.tone==t&&s.voice==v,"persistent profile");}
  else if(op=="assert-stopwatch-laps"){assert_true(rio_app_model()->stopwatch_lap_count==arg<unsigned>(in),"recorded laps");}
  else if(op=="assert-appearance"){int n=arg<int>(in);assert_true(rio_app_get_daily_settings().appearance==n,"appearance");}
  else if(op=="assert-volume"){int n=arg<int>(in);assert_true(rio_app_model()->volume==n,"volume");}
  else if(op=="assert-speech"){int n=arg<int>(in);assert_true(rio_app_model()->speech_active==(n!=0),"speech");}
  else if(op=="assert-calc"){auto v=strarg(in);assert_true(v==rio_app_model()->calc.display,"calculator display");}
  else if(op=="assert-timer"){int n=arg<int>(in);assert_true(rio_app_model()->timer_seconds==n,"timer");}
  else if(op=="assert-clock"){auto v=strarg(in);assert_true(v==rio_app_model()->time,"clock "+v);}
  else if(op=="assert-date"){auto v=strarg(in);assert_true(v==rio_app_model()->date,"date "+v);}
  else if(op=="assert-alarm-ringing"){int n=arg<int>(in);assert_true(rio_app_model()->alarm_ringing==(n!=0),"alarm ringing");}
  else if(op=="assert-timer-ringing"){int n=arg<int>(in);assert_true(rio_app_model()->timer_ringing==(n!=0),"timer ringing");}
  else if(op=="assert-stopwatch"){int n=arg<int>(in);assert_true(rio_app_model()->stopwatch_seconds==unsigned(n),"stopwatch");}
  else if(op=="assert-dnd"){int n=arg<int>(in);assert_true(rio_app_model()->dnd==(n!=0),"do not disturb");}
  else if(op=="assert-muted"){int n=arg<int>(in);assert_true(rio_app_model()->muted==(n!=0),"mute");}
  else if(op=="assert-alarm-enabled"){int n=arg<int>(in);assert_true(rio_app_model()->alarm_enabled==(n!=0),"alarm enabled");}
  else if(op=="assert-alarm-minutes"){int n=arg<int>(in);assert_true(rio_app_model()->alarm_minutes==unsigned(n),"alarm minutes");}
  else if(op=="assert-clock-valid"){int n=arg<int>(in);assert_true(rio_app_model()->civil_time_valid==(n!=0),"clock source valid");}
  else if(op=="assert-music"){int n=arg<int>(in);assert_true(rio_app_model()->playing==(n!=0),"playing");}
  else throw std::runtime_error("unknown command: "+op);
  return 0;
}
void run_stream(std::istream& in,bool demo,rio_host_time::FitnessStore& fitness){
  std::string line;unsigned line_no=0;
  while(std::getline(in,line)){++line_no;try{bool stop=run_line(line,demo);fitness.sync();if(stop)break;}catch(const std::exception&e){throw std::runtime_error("line "+std::to_string(line_no)+": "+e.what());}}
}
}
int main(int argc,char**argv){
  bool demo=false,interactive=false,initialized=false,legacy_ui=false,waveshare=false;std::string output,script,svg_asset_path;
  rio_host_assets::Pack svg_pack;
  uint32_t wait_ms=250;std::string settings_path,gateway_endpoint,fitness_path,app_pubkey,app_store,app_import;
  try{
    for(int i=1;i<argc;++i){
      std::string a=argv[i];auto next=[&](){if(++i>=argc)throw std::runtime_error("missing argument "+a);return std::string(argv[i]);};
      if(a=="--demo")demo=true;
      else if(a=="--waveshare")waveshare=true;
      else if(a=="--panel-pixels"){panel_pixels=true;waveshare=true;}
      else if(a=="--interactive")interactive=true;
#ifdef RIO_ENABLE_GATEWAY
      else if(a=="--gateway")gateway_endpoint=next();
#endif
      else if(a=="--output")output=next();
      else if(a=="--svg-assets")svg_asset_path=next();
      else if(a=="--legacy-ui")legacy_ui=true;
      else if(a=="--settings")settings_path=next();
      else if(a=="--fitness-file")fitness_path=next();
#ifdef RIO_ENABLE_MINI_APPS
      else if(a=="--app-pubkey")app_pubkey=next();else if(a=="--app-store")app_store=next();else if(a=="--app-import")app_import=next();
#endif
      else if(a=="--script")script=next();
      else if(a=="--wait"){auto v=std::stoul(next());if(v>300000)throw std::runtime_error("wait out of range");wait_ms=uint32_t(v);}
      else if(a=="--help"){std::cout<<"rios_watch [--waveshare] [--panel-pixels] [--demo] [--output path.png|.ppm] [--script commands.txt] [--interactive] [--wait ms] [--settings path] [--fitness-file owner-path] [--svg-assets asset-pack]\n";
#ifdef RIO_ENABLE_GATEWAY
      std::cout<<"Optional --gateway http://127.0.0.1:8765 (token in RIO_GATEWAY_TOKEN)\n";
#endif
      return 0;}
      else throw std::runtime_error("unknown option "+a);
    }
    if(!init())throw std::runtime_error("LVGL init failed");initialized=true;
    svg_pack.open(svg_asset_path,legacy_ui);
    rio_app_init_profile(demo,waveshare?RIO_PROFILE_WAVESHARE_146:RIO_PROFILE_REFERENCE);
#ifdef RIO_ENABLE_MINI_APPS
    std::unique_ptr<RioMiniHost> mini;
    if(!app_pubkey.empty()||!app_store.empty()||!app_import.empty()){
      if(app_pubkey.empty()||app_store.empty())throw std::runtime_error("explicit --app-pubkey and --app-store required");
      mini=std::make_unique<RioMiniHost>(app_pubkey,app_store);if(!mini->valid())throw std::runtime_error("mini apps trust/storage invalid");
      if(!app_import.empty()&&!mini->offer(app_import))throw std::runtime_error("signed package rejected");
    }
#endif
    // The first authenticated schedule snapshot must see the real system clock.
    if(!demo&&!rio_host_time::sync_system_clock())std::cerr<<"Host local clock unavailable\n";
#ifdef RIO_ENABLE_GATEWAY
    if(!gateway_endpoint.empty()){
      if(demo)throw std::runtime_error("gateway cannot run in DEMO mode");
      const char* token=std::getenv("RIO_GATEWAY_TOKEN");
      if(!token)throw std::runtime_error("set RIO_GATEWAY_TOKEN");
      gateway=std::make_unique<RioGatewayHost>(gateway_endpoint,token);
      (void)gateway->sync();
    }
#endif
    if(!fitness_path.empty()&&fitness_path==settings_path)throw std::runtime_error("fitness and settings files must differ");
    rio_host_time::SettingsStore settings(settings_path);settings.load();rio_host_time::FitnessStore fitness(fitness_path);fitness.load();
    advance_app(wait_ms);refresh();
    if(!script.empty()){std::ifstream in(script);if(!in)throw std::runtime_error("can't open script "+script);run_stream(in,demo,fitness);}
    if(interactive)run_stream(std::cin,demo,fitness);
    if(output.empty()&&script.empty()&&!interactive)output="host-home.png";
    if(!output.empty()&&!snapshot(output,panel_pixels))throw std::runtime_error("snapshot failed");
    settings.sync();fitness.sync();state_log();
#ifdef RIO_ENABLE_GATEWAY
    gateway.reset();
#endif
    shutdown();return 0;
  }catch(const std::exception&e){std::cerr<<"ERROR: "<<e.what()<<'\n';if(initialized)shutdown();return 1;}
}
#endif
