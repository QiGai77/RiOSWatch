#pragma once
#include "rio_ui.h"
// One shared order for the native touch launcher and crown navigation.
namespace rio_launcher {
inline constexpr RioApp order[]={
 RIO_APP_CLOCK,RIO_APP_CALENDAR,RIO_APP_ALARM,RIO_APP_TIMER,RIO_APP_STOPWATCH,RIO_APP_WORLD_CLOCK,
 RIO_APP_NOTIFICATIONS,RIO_APP_PHONE,RIO_APP_MUSIC,RIO_APP_LOCAL_MUSIC,RIO_APP_FILES,RIO_APP_CONNECTORS,
 RIO_APP_HEALTH,RIO_APP_WORKOUT,RIO_APP_HEALTH_HISTORY,RIO_APP_LEVEL,RIO_APP_NOISE,
 RIO_APP_WEATHER,RIO_APP_CALCULATOR,RIO_APP_FLASHLIGHT,RIO_APP_CAMERA,RIO_APP_MINI_APPS,RIO_APP_SKILLS,
 RIO_APP_SETTINGS,RIO_APP_CONTROLS,RIO_APP_BATTERY,RIO_APP_AUTOMATIONS,RIO_APP_ABOUT};
inline constexpr int starts[]={0,6,12,17,23,28};
inline constexpr const char* names[]={"Daily","Connected","Health","Tools","System"};
inline constexpr int count=28,groups=5;
constexpr int index(unsigned app){for(int i=0;i<count;++i)if(unsigned(order[i])==app)return i;return -1;}
constexpr int group(unsigned app){const int i=index(app);for(int g=0;g<groups;++g)if(i>=starts[g]&&i<starts[g+1])return g;return 0;}

// Product-specific app catalogue. The reference is kept for existing host fixtures.
inline constexpr RioApp waveshare_order[]={
 RIO_APP_SETTINGS,RIO_APP_CONNECTORS,RIO_APP_SKILLS,RIO_APP_AUTOMATIONS,RIO_APP_FILES,RIO_APP_NOTIFICATIONS,
 RIO_APP_CLOCK,RIO_APP_CALENDAR,RIO_APP_ALARM,RIO_APP_TIMER,RIO_APP_STOPWATCH,RIO_APP_WORLD_CLOCK,
 RIO_APP_PHONE,RIO_APP_MUSIC,RIO_APP_CAMERA,RIO_APP_WEATHER,
 RIO_APP_LEVEL,RIO_APP_CALCULATOR,RIO_APP_FLASHLIGHT,RIO_APP_CONTROLS,RIO_APP_BATTERY,RIO_APP_ABOUT};
inline constexpr int waveshare_starts[]={0,6,12,16,22};
inline constexpr const char* waveshare_names[]={"Agent","Everyday","Connected","Tools"};
inline constexpr RioApp waveshare_music_order[]={
 RIO_APP_SETTINGS,RIO_APP_CONNECTORS,RIO_APP_SKILLS,RIO_APP_AUTOMATIONS,RIO_APP_FILES,RIO_APP_NOTIFICATIONS,
 RIO_APP_CLOCK,RIO_APP_CALENDAR,RIO_APP_ALARM,RIO_APP_TIMER,RIO_APP_STOPWATCH,RIO_APP_WORLD_CLOCK,RIO_APP_LOCAL_MUSIC,
 RIO_APP_PHONE,RIO_APP_MUSIC,RIO_APP_CAMERA,RIO_APP_WEATHER,
 RIO_APP_LEVEL,RIO_APP_CALCULATOR,RIO_APP_FLASHLIGHT,RIO_APP_CONTROLS,RIO_APP_BATTERY,RIO_APP_ABOUT};
inline constexpr int waveshare_music_starts[]={0,6,13,17,23};
struct Catalog{
 const RioApp* order;const int* starts;const char*const* names;int count,groups;
 constexpr int index(unsigned app)const{for(int i=0;i<count;++i)if(unsigned(order[i])==app)return i;return -1;}
 constexpr int group(unsigned app)const{const int i=index(app);for(int g=0;g<groups;++g)if(i>=starts[g]&&i<starts[g+1])return g;return 0;}
 constexpr bool supports(unsigned app)const{return index(app)>=0;}
};
inline constexpr Catalog reference{order,starts,names,count,groups};
inline constexpr Catalog waveshare{waveshare_order,waveshare_starts,waveshare_names,22,4};
inline constexpr Catalog waveshare_music{waveshare_music_order,waveshare_music_starts,waveshare_names,23,4};
constexpr const Catalog& catalog(RioDeviceProfile profile,bool local_music=false){
 return profile==RIO_PROFILE_WAVESHARE_146?(local_music?waveshare_music:waveshare):reference;
}
}
