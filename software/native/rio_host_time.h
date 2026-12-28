// Linux/WSL host only. No host filesystem or POSIX code enters the MCU core.
#pragma once
#include "rio_app.h"
#include <ctime>
#include <fstream>
#include <stdexcept>
#include <string>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
namespace rio_host_time {
inline bool sync_system_clock(){
 const std::time_t utc=std::time(nullptr);const std::tm* local=std::localtime(&utc);
 if(!local)return false;char tz[16]={};
 if(!std::strftime(tz,sizeof tz,"%z",local))return false;
 if(std::strlen(tz)!=5||(tz[0]!='+'&&tz[0]!='-'))return false;
 for(int i=1;i<5;i++)if(tz[i]<'0'||tz[i]>'9')return false;
 const int h=(tz[1]-'0')*10+tz[2]-'0',min=(tz[3]-'0')*10+tz[4]-'0';
 if(h>14||min>59)return false;
 return rio_app_set_utc_time(int64_t(utc),int16_t((tz[0]=='-'?-1:1)*(h*60+min)));
}
inline bool same(const RioLocalSettings& a,const RioLocalSettings& b){
 return a.volume==b.volume&&a.muted==b.muted&&a.alarm_enabled==b.alarm_enabled&&a.alarm_minutes==b.alarm_minutes;
}
class SettingsStore {
 std::string path;RioDailySettings saved{};bool loaded=false;
 bool regular_or_missing(){
  struct stat st{}; if(lstat(path.c_str(),&st)==0){if(!S_ISREG(st.st_mode))throw std::runtime_error("settings path is not a regular file");return true;}
  if(errno==ENOENT)return false;throw std::runtime_error("cannot inspect settings file");
 }
 static void write_all(int fd,const std::string& body){
  size_t off=0;while(off<body.size()){
   ssize_t n=write(fd,body.data()+off,body.size()-off);
   if(n<0&&errno==EINTR)continue;
   if(n<=0)throw std::runtime_error("settings write failed");off+=size_t(n);
  }
 }
public:
 explicit SettingsStore(std::string p):path(std::move(p)){}
 void load(){
  if(path.empty())return;
  if(!regular_or_missing())return;
  std::ifstream in(path);std::string magic,key;int v=-1,m=-1,a=-1,minutes=-1,brightness=70,dnd=0,last=-1,appearance=0,island=RIO_ISLAND_DEFAULT,onboarding=0,configured=0,language=0,name=0,persona=0,tone=0,voice=0;
  if(!(in>>magic)||(magic!="RIOS_SETTINGS_V1"&&magic!="RIOS_SETTINGS_V2"&&magic!="RIOS_SETTINGS_V3"&&magic!="RIOS_SETTINGS_V4")||!(in>>key>>v)||key!="volume"||
     !(in>>key>>m)||key!="muted"||!(in>>key>>a)||key!="alarm_enabled"||
     !(in>>key>>minutes)||key!="alarm_minutes"||v<0||v>100||m<0||m>1||a<0||a>1||minutes<0||minutes>=1440)
      throw std::runtime_error("invalid RiOS settings (left unchanged)");
  if(magic!="RIOS_SETTINGS_V1"&&(!(in>>key>>brightness)||key!="brightness"||!(in>>key>>dnd)||key!="dnd"||!(in>>key>>last)||key!="last_alarm_day"||brightness<25||brightness>100||dnd<0||dnd>1||last< -1||last>47482))
   throw std::runtime_error("invalid RiOS V2 settings (left unchanged)");
  if((magic=="RIOS_SETTINGS_V3"||magic=="RIOS_SETTINGS_V4")&&(!(in>>key>>appearance)||key!="appearance"||appearance<0||appearance>=12))
   throw std::runtime_error("invalid RiOS appearance");
  if(magic=="RIOS_SETTINGS_V4"&&(!(in>>key>>island)||key!="island_mask"||!(in>>key>>onboarding)||key!="onboarding_done"||!(in>>key>>configured)||key!="profile_configured"||!(in>>key>>language)||key!="language"||!(in>>key>>name)||key!="name_choice"||!(in>>key>>persona)||key!="persona"||!(in>>key>>tone)||key!="tone"||!(in>>key>>voice)||key!="voice"||island<0||island>31||onboarding<0||onboarding>1||configured<0||configured>1||language<0||language>2||name<0||name>2||persona<0||persona>2||tone<0||tone>2||voice<0||voice>1))
   throw std::runtime_error("invalid RiOS V4 profile (left unchanged)");
  if(in>>key)throw std::runtime_error("unexpected settings fields (left unchanged)");
  RioDailySettings s{uint8_t(v),uint8_t(m),uint8_t(a),uint8_t(brightness),uint8_t(dnd),uint16_t(minutes),int32_t(last),uint8_t(appearance),uint8_t(island),uint8_t(onboarding),uint8_t(configured),uint8_t(language),uint8_t(name),uint8_t(persona),uint8_t(tone),uint8_t(voice)};
  if(!rio_app_set_daily_settings(s))throw std::runtime_error("settings rejected");
  saved=s;loaded=true;rio_app_set_daily_capabilities(false,false,true,false);
 }
 void sync(){
  if(path.empty())return;
  auto s=rio_app_get_daily_settings();if(loaded&&rio_daily::prefs_equal(s,saved))return;
  regular_or_missing();
  std::string pattern=path+".tmp.XXXXXX";int fd=mkstemp(pattern.data());if(fd<0)throw std::runtime_error("cannot create settings temporary file");
  try{
   const std::string body="RIOS_SETTINGS_V4\nvolume "+std::to_string(s.volume)+"\nmuted "+std::to_string(s.muted)+"\nalarm_enabled "+std::to_string(s.alarm_enabled)+"\nalarm_minutes "+std::to_string(s.alarm_minutes)+"\nbrightness "+std::to_string(s.brightness)+"\ndnd "+std::to_string(s.dnd)+"\nlast_alarm_day "+std::to_string(s.last_alarm_day)+"\nappearance "+std::to_string(s.appearance)+"\nisland_mask "+std::to_string(s.island_mask)+"\nonboarding_done "+std::to_string(s.onboarding_done)+"\nprofile_configured "+std::to_string(s.profile_configured)+"\nlanguage "+std::to_string(s.language)+"\nname_choice "+std::to_string(s.name_choice)+"\npersona "+std::to_string(s.persona)+"\ntone "+std::to_string(s.tone)+"\nvoice "+std::to_string(s.voice)+"\n";
   write_all(fd,body);if(fsync(fd)!=0)throw std::runtime_error("settings fsync failed");
   int result=close(fd);fd=-1;if(result!=0)throw std::runtime_error("settings close failed");
   if(rename(pattern.c_str(),path.c_str())!=0)throw std::runtime_error("settings atomic rename failed");
   saved=s;loaded=true;rio_app_set_daily_capabilities(false,false,true,false);
  }catch(...){if(fd>=0)close(fd);unlink(pattern.c_str());throw;}
 }
};
}
