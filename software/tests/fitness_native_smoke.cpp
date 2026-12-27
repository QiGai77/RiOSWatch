#include "rio_app.h"
#include "rio_host.h"
#include "../native/rio_fitness_store.h"
#include <cstdio>
#include <filesystem>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
void tick(uint32_t ms){rio_app_tick(ms);}
void act(RioAction a,uint32_t v=0){rio_app_dispatch(a,v,nullptr);rio_host::advance(60,tick);}
int main(int argc,char**argv){using namespace rio_host;auto out=std::filesystem::path(argc>1?argv[1]:"fitness-preview");std::filesystem::create_directories(out);
 auto file=(out/"owner-selected-test-record.bin").string();std::filesystem::remove(file);
 CHECK(init());rio_app_init(false);CHECK(rio_app_set_utc_time(1798280640,0));rio_app_set_gps_sources(RIO_GPS_LOCAL);
 rio_host_time::FitnessStore store(file);store.load();act(RIO_ACT_DETAIL,RIO_APP_WORKOUT);
 CHECK(snapshot((out/"workout-ready.png").string()));tap(322,292,tick);CHECK(rio_app_model()->fitness.selected==RIO_GPS_LOCAL);
 tap(146,352,tick);CHECK(rio_app_fitness_requested_gps()==RIO_GPS_LOCAL);
 RioGpsFix x{1000000,1000000,1798280640,100,200,8,true};auto generation=rio_app_fitness_requested_generation();CHECK(generation&&!rio_app_submit_gps_fix_scoped(RIO_GPS_LOCAL,generation+1,&x)&&rio_app_submit_gps_fix_scoped(RIO_GPS_LOCAL,generation,&x));
 rio_app_tick(2500);x.utc_seconds+=2;x.lat_e6+=54;CHECK(rio_app_submit_gps_fix(RIO_GPS_LOCAL,&x));advance(100,tick);
 CHECK(rio_app_model()->fitness.current.distance_cm>500);CHECK(snapshot((out/"workout-test-fixture.png").string()));
 tap(322,352,tick);CHECK(rio_app_fitness_requested_gps()==RIO_GPS_NONE&&rio_app_model()->fitness.workout_count==1&&!rio_app_submit_gps_fix_scoped(RIO_GPS_LOCAL,generation,&x));
 tap(233,414,tick);CHECK(rio_app_model()->fitness.history_open);CHECK(snapshot((out/"route-test-fixture.png").string()));
 act(RIO_ACT_DETAIL,RIO_APP_HEALTH_HISTORY);tap(150,365,tick);CHECK(rio_app_model()->fitness.health_logging);
 RioLocalSensors sample{};sample.valid=RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS;sample.heart_bpm=77;sample.spo2_pct=98;sample.steps_today=1234;rio_app_set_local_sensors(&sample);
 CHECK(rio_app_model()->fitness.health_count==1);store.sync();CHECK(std::filesystem::file_size(file)==RIO_FITNESS_RECORD_BYTES);
 rio_app_init(false);rio_host_time::FitnessStore again(file);again.load();CHECK(rio_app_model()->fitness.workout_count==1&&rio_app_model()->fitness.health_count==1&&!rio_app_model()->fitness.health_logging);
 act(RIO_ACT_DETAIL,RIO_APP_HEALTH_HISTORY);CHECK(snapshot((out/"health-history-test-fixture.png").string()));tap(314,365,tick);CHECK(rio_app_model()->fitness.clear_confirm);tap(148,359,tick);CHECK(!rio_app_model()->fitness.clear_confirm&&rio_app_model()->fitness.health_count==1);
 shutdown();std::filesystem::remove(file);std::puts("PASS real native LVGL workout GPS permission, touch, route preview, health log, atomic host restore and cancellation");return 0;}
