// Native LVGL onboarding view smoke test. Link with rios_host_backend and rios_app_core.
#include "rio_onboarding_visual.h"
#include "rio_host.h"
#include "rio_svg_bridge.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <filesystem>

namespace {
int closes=0,applies=0;unsigned chosen=99;
void dispatch(RioAction a,uint32_t v,void*){
 if((int)a==RIO_ONBOARDING_CLOSE)++closes;
 if((int)a==RIO_ONBOARDING_ACCENT){++applies;chosen=v;}
}
bool has(lv_obj_t*o,const char*label){
 if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),label))return true;
 for(unsigned i=0;i<lv_obj_get_child_count(o);i++)if(has(lv_obj_get_child(o,i),label))return true;
 return false;
}
}
#define REQUIRE(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char**argv){
 using namespace rio_host;
 REQUIRE(init());FILE*assets=argc>2?std::fopen(argv[2],"rb"):nullptr;REQUIRE(argc<=2||assets);if(assets)rio_svg_bridge::configure([](uint32_t o,uint8_t*d,size_t n,void*c){auto*f=static_cast<FILE*>(c);return std::fseek(f,o,SEEK_SET)==0&&std::fread(d,1,n,f)==n;},assets);if(argc>1)std::filesystem::create_directories(argv[1]);RioModel m{};std::snprintf(m.time,sizeof m.time,"10:24");
 auto*v=rio_onboarding_visual_create(lv_screen_active(),&m,{dispatch,nullptr,nullptr});REQUIRE(v!=nullptr);
 auto frame=[&](const char*name){advance(30);refresh();return argc<2||snapshot(std::string(argv[1])+"/"+name+".png");};
 REQUIRE(has(v,"I'm RIO")||(assets&&has(v,"Start")));REQUIRE(frame("01-welcome"));
 tap(233,375);REQUIRE(has(v,"Which language?"));REQUIRE(frame("02-language"));
 REQUIRE(rio_onboarding_visual_turn(v,1));tap(295,382);REQUIRE(has(v,"What should I call you?"));REQUIRE(frame("03-name"));
 tap(233,214);tap(295,382);REQUIRE(has(v,"No phone connected"));REQUIRE(frame("04-phone"));
 tap(295,382);REQUIRE(has(v,"Gateway offline"));REQUIRE(frame("05-gateway"));
 m.demo=true;m.online=true;rio_onboarding_visual_refresh(v,&m);REQUIRE(has(v,"Demo gateway"));
 m.demo=false;m.online=false;rio_onboarding_visual_refresh(v,&m);REQUIRE(has(v,"Gateway offline"));
 tap(295,382);REQUIRE(has(v,"Link your computer"));REQUIRE(frame("06-computer"));
 tap(295,382);REQUIRE(has(v,"How should I work?"));REQUIRE(frame("07-persona"));
 tap(295,382);REQUIRE(has(v,"What tone?")||(assets&&has(v,"Calm")));REQUIRE(frame("08-tone"));
 tap(295,382);REQUIRE(has(v,"Accent"));tap(301,295);REQUIRE(has(v,"Lilac"));REQUIRE(frame("09-accent"));
 tap(294,378);REQUIRE(applies==1&&chosen==2);REQUIRE(has(v,"Pick a brain"));REQUIRE(frame("10-model"));
 tap(295,382);REQUIRE(has(v,"Talk to RIO"));REQUIRE(frame("11-voice-test"));
 tap(295,382);REQUIRE(has(v,"Three moves")||assets);REQUIRE(frame("12-gestures"));
 REQUIRE(rio_onboarding_visual_click(v));REQUIRE(has(v,"All set")||(assets&&has(v,"Open RIO")));REQUIRE(frame("13-done"));
 tap(233,382);REQUIRE(closes==1);
 lv_obj_delete(v);
 v=rio_onboarding_visual_create(lv_screen_active(),&m,{dispatch,nullptr,nullptr});REQUIRE(v);
 tap(194,421);REQUIRE(has(v,"Personalize"));REQUIRE(frame("14-personalize"));
 tap(233,149);REQUIRE(has(v,"How should I work?"));REQUIRE(frame("15-persona"));
 REQUIRE(rio_onboarding_visual_back(v));tap(233,210);REQUIRE(has(v,"Voice"));REQUIRE(frame("16-voice"));
 REQUIRE(rio_onboarding_visual_back(v));tap(233,265);REQUIRE(has(v,"Actual capability depends on device"));REQUIRE(frame("17-wake"));
 REQUIRE(rio_onboarding_visual_back(v));tap(233,333);REQUIRE(has(v,"Accent"));REQUIRE(frame("18-accent"));
 REQUIRE(rio_onboarding_visual_back(v));REQUIRE(rio_onboarding_visual_back(v));REQUIRE(has(v,"I'm RIO")||(assets&&has(v,"Start")));
 tap(301,422);REQUIRE(closes==2);
 rio_svg_bridge::configure(nullptr,nullptr);if(assets)std::fclose(assets);shutdown();std::puts("PASS native onboarding touch / crown / offline truth / explicit accent / skip");
}
