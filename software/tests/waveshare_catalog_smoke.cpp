#include "rio_launcher.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <initializer_list>
int main(){
 const auto& c=rio_launcher::catalog(RIO_PROFILE_WAVESHARE_146);
 assert(c.count==22&&c.groups==4&&c.order[0]==RIO_APP_SETTINGS);
 for(int i=0;i<c.count;i++)assert(c.index(c.order[i])==i);
 for(auto a:{RIO_APP_HEALTH,RIO_APP_HEALTH_HISTORY,RIO_APP_WORKOUT,RIO_APP_LOCAL_MUSIC,RIO_APP_NOISE,RIO_APP_MINI_APPS})assert(!c.supports(a));
 const auto& sd=rio_launcher::catalog(RIO_PROFILE_WAVESHARE_146,true);
 assert(sd.count==23&&sd.groups==4&&sd.supports(RIO_APP_LOCAL_MUSIC));
 assert(sd.group(RIO_APP_LOCAL_MUSIC)==1);
 for(int i=0;i<sd.count;i++)assert(sd.index(sd.order[i])==i);
 for(auto a:{RIO_APP_HEALTH,RIO_APP_HEALTH_HISTORY,RIO_APP_WORKOUT,RIO_APP_NOISE,RIO_APP_MINI_APPS})assert(!sd.supports(a));
 RioLocalSensors s{};s.valid=RIO_SENSOR_VOLTAGE;s.battery_mv=3800;assert(rio_daily::sanitize(s).valid==RIO_SENSOR_VOLTAGE);
 s.battery_mv=0;assert(rio_daily::sanitize(s).valid==0);
}
