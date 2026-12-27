#include "rio_app.h"
#include "rio_host.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <vector>
#include <utility>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static std::vector<std::pair<RioAction,uint32_t>> calls;
static void hook(RioAction a,uint32_t id,void*){calls.emplace_back(a,id);}
static void tick(uint32_t ms){rio_app_tick(ms);}
static void act(RioAction a,uint32_t id=0){rio_app_dispatch(a,id,nullptr);rio_host::advance(50,tick);}
static void app(RioApp a){act(RIO_ACT_DETAIL,a);}
int main(int argc,char**argv){
 using namespace rio_host;auto path=std::filesystem::path(argc>1?argv[1]:"watch-service-smoke");std::filesystem::create_directories(path);
 CHECK(init());rio_app_init(false);CHECK(rio_app_set_service_session(hook,nullptr,true,1));
 RioWatchServices s{};s.music_volume=70;s.music_position_ms=-1;s.music_status=RIO_DATA_AVAILABLE;s.music_selected_valid=true;
 s.weather={RIO_DATA_AVAILABLE,"Nanjing","Partly cloudy",12.5f,2};
 s.notifications_status=RIO_DATA_AVAILABLE;s.notification_count=2;s.unread=1;
 s.notifications[0]={123,false,"Messages","A fixture reminder","Bring the test report.","2026-12-26T09:00:00Z"};
 s.notifications[1]={124,true,"Calendar","Fixture appointment","Review.","2026-12-26T09:01:00Z"};
 s.music_selected={10,242000,"Fixture track","Fixture artist"};s.playlist_count=2;s.playlist[0]=s.music_selected;s.playlist[1]={11,160000,"Another track","Fixture artist"};
 s.battery_pct={RIO_DATA_AVAILABLE,76};s.charging={RIO_DATA_AVAILABLE,1};s.accel_x_g={RIO_DATA_AVAILABLE,0};s.accel_y_g={RIO_DATA_AVAILABLE,0};s.accel_z_g={RIO_DATA_AVAILABLE,1};s.noise_dbfs={RIO_DATA_AVAILABLE,-22.5f};
 CHECK(!rio_app_set_watch_services_scoped(2,1,&s));CHECK(rio_app_set_watch_services_scoped(1,1,&s));CHECK(!rio_app_set_watch_services_scoped(1,1,&s));
 auto invalid=s;invalid.accel_x_g.value=NAN;CHECK(!rio_app_set_watch_services_scoped(1,2,&invalid));invalid=s;invalid.notifications[1].id=123;CHECK(!rio_app_set_watch_services_scoped(1,2,&invalid));CHECK(rio_app_model()->watch_services_seq==1);
 app(RIO_APP_WEATHER);CHECK(snapshot((path/"weather.png").string()));app(RIO_APP_NOTIFICATIONS);CHECK(snapshot((path/"notifications.png").string()));
 act(RIO_ACT_NOTIFICATION_READ,999);CHECK(calls.empty());act(RIO_ACT_NOTIFICATION_READ,124);CHECK(calls.empty());
 tap(232,208,tick);CHECK(calls.empty());tap(317,307,tick);CHECK(calls.size()==1&&calls.back()==std::make_pair(RIO_ACT_NOTIFICATION_READ,uint32_t(123)));CHECK(!rio_app_model()->watch_services.notifications[0].read);
 s.notifications[0].read=true;s.unread=0;CHECK(rio_app_set_watch_services_scoped(1,2,&s));advance(100,tick);calls.clear();tap(317,307,tick);CHECK(calls.empty());
 s.phone.connected=true;s.phone.state=RIO_CALL_IDLE;CHECK(rio_app_set_watch_services_scoped(1,3,&s));app(RIO_APP_CAMERA);CHECK(snapshot((path/"camera-connected.png").string()));calls.clear();tap(233,190,tick);CHECK(calls.empty());
 app(RIO_APP_MUSIC);CHECK(snapshot((path/"music.png").string()));tap(233,230,tick);CHECK(calls.size()==1&&calls.back().first==RIO_ACT_PLAY_PAUSE);CHECK(!rio_app_model()->watch_services.music_playing);
 tap(325,292,tick);CHECK(calls.back()==std::make_pair(RIO_ACT_VOLUME_UP,uint32_t(80)));CHECK(rio_app_model()->watch_services.music_volume==70);tap(232,354,tick);CHECK(calls.back()==std::make_pair(RIO_ACT_TRACK_SELECT,uint32_t(10)));
 s.music_playing=true;CHECK(rio_app_set_watch_services_scoped(1,4,&s));advance(100,tick);CHECK(rio_app_model()->playing);CHECK(snapshot((path/"music-playing.png").string()));
 app(RIO_APP_BATTERY);CHECK(snapshot((path/"battery.png").string()));app(RIO_APP_LEVEL);CHECK(snapshot((path/"level.png").string()));app(RIO_APP_NOISE);CHECK(snapshot((path/"noise.png").string()));
 s.weather.status=RIO_DATA_STALE;CHECK(rio_app_set_watch_services_scoped(1,5,&s));app(RIO_APP_WEATHER);CHECK(snapshot((path/"weather-stale.png").string()));s.weather={};s.weather.status=RIO_DATA_STALE;CHECK(rio_app_set_watch_services_scoped(1,6,&s));advance(50,tick);CHECK(snapshot((path/"weather-stale-empty.png").string()));
 CHECK(rio_app_set_service_session(nullptr,nullptr,false,1));CHECK(!rio_app_model()->watch_services_seq&&!rio_app_model()->watch_services.notification_count&&!rio_app_model()->playing);
 CHECK(!rio_app_set_watch_services_scoped(1,7,&s));app(RIO_APP_CAMERA);CHECK(snapshot((path/"camera-offline.png").string()));app(RIO_APP_NOTIFICATIONS);CHECK(snapshot((path/"notifications-offline.png").string()));
 CHECK(rio_app_set_service_session(hook,nullptr,true,2));CHECK(rio_app_set_watch_services_scoped(2,1,&s));shutdown();
 std::puts("PASS authorized scoped service snapshot, validation, notification read and music touch events, authoritative reconciliation, disconnect clearing, real LVGL screenshots");return 0;
}
