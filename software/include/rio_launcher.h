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
}
