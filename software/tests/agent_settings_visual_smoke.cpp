#include "rio_agent_settings_visual.h"
#include "rio_host.h"
#include "rio_svg_bridge.h"
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

struct Event { RioAction action; uint32_t id; };
static std::vector<Event> events;
static void dispatch(RioAction a,uint32_t id,void*){events.push_back({a,id});}
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);return 1;} } while(0)
int main(int argc,char** argv){
 using namespace rio_host;
 CHECK(init());
 FILE*assets=argc>2?std::fopen(argv[2],"rb"):nullptr;CHECK(argc<=2||assets);if(assets)rio_svg_bridge::configure([](uint32_t o,uint8_t*d,size_t n,void*c){auto*f=static_cast<FILE*>(c);return std::fseek(f,o,SEEK_SET)==0&&std::fread(d,1,n,f)==n;},assets);
 const std::string dir=argc>1?argv[1]:"agent-settings-preview";
 std::filesystem::create_directories(dir);
 RioModel m{};m.online=true;std::strcpy(m.time,"10:24");std::strcpy(m.chat_model,"DeepSeek Flash");
 m.watch_services.skills.state=RIO_SKILLS_CONFIGURED;
 m.watch_services.skills.count=3;
 std::strcpy(m.watch_services.skills.aliases[0],"PCB-review");
 std::strcpy(m.watch_services.skills.aliases[1],"firmware-build");
 std::strcpy(m.watch_services.skills.aliases[2],"course-report");
 m.approval_valid=true;m.approval.id=42;
 std::strcpy(m.approval.action,"Run build?");std::strcpy(m.approval.scope,"Build app/debug - No network");
 m.watch_services.automations={true,3,2,1,120};
 m.watch_services.connectors[0]=RIO_CONNECTOR_VERIFIED;
 m.watch_services.connectors[1]=RIO_CONNECTOR_REAUTHORIZE;
 m.watch_services.connectors[2]=RIO_CONNECTOR_VERIFIED;
 m.watch_services.connectors[3]=RIO_CONNECTOR_NOT_CONFIGURED;
 m.watch_services.connectors[4]=RIO_CONNECTOR_UNVERIFIED;
 m.chat_count=2;m.chat[0].role=RIO_CHAT_USER;std::strcpy(m.chat[0].text,"Generate a course report");m.chat[1].role=RIO_CHAT_RIO;std::strcpy(m.chat[1].text,"Your report is ready to review.");
 std::strcpy(m.chat_style,"Engineer");
 auto*v=rio_agent_settings_create(lv_screen_active(),&m,{dispatch,nullptr});CHECK(v);
 auto snap=[&](const char*s){advance(80);refresh();return snapshot(dir+"/"+s+".png");};
 CHECK(snap("dashboard"));
 tap(104,284);CHECK(snap("models"));
 tap(220,130);CHECK(snap("model-detail"));
 CHECK(rio_agent_settings_back(v));
 CHECK(rio_agent_settings_back(v));
 tap(170,284);CHECK(snap("approvals"));
 tap(230,374);CHECK(events.size()==1&&events.back().action==RIO_ACT_APPROVAL_VIEW&&events.back().id==42);
 CHECK(rio_agent_settings_back(v));
 tap(235,353);CHECK(snap("more"));
 tap(225,295);CHECK(snap("skills"));
 CHECK(rio_agent_settings_back(v));
 tap(226,133);CHECK(snap("personalization"));
 tap(233,418);CHECK(events.size()==2&&events.back().action==(RioAction)162);
 CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 CHECK(!rio_agent_settings_back(v));
 // Visit each of the remaining concept routes by ordinary native touch.
 tap(104,284);tap(220,186);CHECK(snap("auto-routing"));
 CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 tap(230,285);CHECK(snap("usage"));CHECK(rio_agent_settings_back(v));
 tap(298,285);CHECK(snap("gateway"));CHECK(rio_agent_settings_back(v));
 tap(366,285);CHECK(snap("memory-privacy"));
 tap(227,244);CHECK(snap("memory-list"));CHECK(rio_agent_settings_back(v));
 tap(125,325);CHECK(snap("new-skill"));CHECK(rio_agent_settings_back(v));
 tap(233,325);CHECK(snap("chat-history"));
 tap(230,137);CHECK(snap("conversation-recap"));CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 tap(337,325);CHECK(snap("remember-chats"));CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 tap(230,352);tap(230,184);CHECK(snap("alerts"));CHECK(rio_agent_settings_back(v));
 tap(230,241);CHECK(snap("connectors"));CHECK(rio_agent_settings_back(v));
 tap(150,353);CHECK(snap("scheduled"));tap(230,348);CHECK(snap("new-schedule"));
 CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 tap(230,132);tap(125,351);CHECK(snap("voice"));
 CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));CHECK(rio_agent_settings_back(v));
 CHECK(!rio_agent_settings_click(v));CHECK(rio_agent_settings_turn(v,1));CHECK(rio_agent_settings_click(v));CHECK(rio_agent_settings_back(v));
 m.online=false;m.approval_valid=false;m.chat_model[0]=0;rio_agent_settings_refresh(v,&m);CHECK(snap("dashboard-offline"));
 lv_obj_delete(v);rio_svg_bridge::configure(nullptr,nullptr);if(assets)std::fclose(assets);shutdown();
 std::puts("PASS Agent settings native touch, back/crown navigation, true approval scope dispatch, setup route, offline refresh");
}
