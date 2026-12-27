#include "rio_fitness.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <cmath>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
std::string nmea(const std::string& s){unsigned sum=0;for(unsigned char c:s)sum^=c;char b[6];std::snprintf(b,sizeof b,"*%02X",sum);return "$"+s+b+"\r\n";}
int main(){using namespace rio_fitness;
 NmeaParser p;RioGpsFix fix{};
 auto r=nmea("GNRMC,120000.0,A,0100.0000,N,00100.0000,E,3.0,90.0,261226,,,A");auto g=nmea("GNGGA,120000.0,0100.0000,N,00100.0000,E,1,08,1.2,5.0,M,0.0,M,,");
 CHECK(!p.feed(r.data(),r.size(),fix));CHECK(p.feed(g.data(),g.size(),fix));CHECK(fix.lat_e6==1000000&&fix.lon_e6==1000000&&fix.satellites==8&&fix.hdop_centi==120&&fix.speed_valid);
 CHECK(!p.feed(g.data(),g.size(),fix));auto bad=r;bad[8]='9';CHECK(!p.feed(bad.data(),bad.size(),fix));
 p.reset();auto no=nmea("GNRMC,120000,V,0100.0000,N,00100.0000,E,0,0,261226,,,N");CHECK(!p.feed(no.data(),no.size(),fix));CHECK(!p.feed(g.data(),g.size(),fix));
 RioGpsFix a=fix,b=fix;a.lon_e6=179999000;b.lon_e6=-179999000;CHECK(distance_m(a,b)>200&&distance_m(a,b)<230);
 static Fitness f,restored;f.init();f.set_sources(RIO_GPS_LOCAL|RIO_GPS_PAIRED);f.clock(true,fix.utc_seconds,0);
 CHECK(!f.submit_gps(RIO_GPS_LOCAL,&fix));CHECK(f.workout_action(3)&&f.view().selected==RIO_GPS_LOCAL);CHECK(f.workout_action(1)&&f.requested_gps()==RIO_GPS_LOCAL);
 CHECK(!f.submit_gps(RIO_GPS_PAIRED,&fix));CHECK(f.submit_gps(RIO_GPS_LOCAL,&fix));
 f.tick(2000);fix.utc_seconds+=2;fix.lat_e6+=54;f.clock(true,fix.utc_seconds,0);CHECK(f.submit_gps(RIO_GPS_LOCAL,&fix));CHECK(f.view().current.distance_valid&&f.view().current.distance_cm>500&&f.view().current.distance_cm<700);
 auto jump=fix;jump.utc_seconds++;jump.lat_e6+=1000000;CHECK(!f.submit_gps(RIO_GPS_LOCAL,&jump));CHECK(f.view().current.rejected_fixes==1);
 CHECK(f.workout_action(1)&&f.requested_gps()==RIO_GPS_NONE);CHECK(!f.submit_gps(RIO_GPS_LOCAL,&fix));CHECK(f.workout_action(1));f.tick(1000);fix.utc_seconds+=4;f.clock(true,fix.utc_seconds,0);CHECK(f.submit_gps(RIO_GPS_LOCAL,&fix));f.tick(5000);CHECK(!f.view().fix_valid);
 CHECK(f.workout_action(2)&&f.view().workout_count==1);CHECK(f.workout_action(5)&&f.view().history_open);
 RioRoutePoint pts[RIO_FITNESS_POINTS]{};auto n=f.copy_route(pts,RIO_FITNESS_POINTS);CHECK(n>=2&&pts[0].break_before&&pts[n-1].break_before);
 RioLocalSensors s{};s.valid=RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS;s.heart_bpm=72;s.spo2_pct=97;s.steps_today=212;
 f.observe(&s);CHECK(!f.view().health_count);CHECK(f.health_action(1));f.observe(&s);CHECK(f.view().health_count==1);f.observe(&s);CHECK(f.view().health_count==1);
 RioSleepInterval sl{uint32_t(fix.utc_seconds-3600),uint32_t(fix.utc_seconds-60),RIO_SLEEP_ASLEEP,90};CHECK(f.submit_sleep(&sl));CHECK(f.view().sleep_valid&&f.view().sleep_seconds_24h==3540);CHECK(!f.submit_sleep(&sl));
 static uint8_t record[RIO_FITNESS_RECORD_BYTES];uint32_t rev=0;CHECK(f.encode(record,sizeof record,&rev)&&rev>=3&&valid_record(record,sizeof record));restored.init();CHECK(restored.restore(record,sizeof record));CHECK(restored.view().workout_count==1&&restored.view().health_count==1&&!restored.view().health_logging);record[50]^=1;CHECK(!valid_record(record,sizeof record));
 CHECK(f.health_action(2));CHECK(f.health_action(3));CHECK(!f.view().workout_count&&!f.view().health_count&&!f.view().sleep_count&&!f.view().health_logging);
 static Fitness longrun;longrun.init();longrun.set_sources(RIO_GPS_LOCAL);CHECK(longrun.workout_action(3)&&longrun.workout_action(1));
 RioGpsFix x=fix;x.speed_valid=false;x.speed_cms=0;
 for(unsigned i=0;i<220;i++){x.utc_seconds+=4;x.lat_e6+=40;CHECK(longrun.submit_gps(RIO_GPS_LOCAL,&x));longrun.tick(4000);}
 CHECK(longrun.view().current.route_reduced&&longrun.view().current.points<=RIO_FITNESS_POINTS&&longrun.view().current.distance_cm>80000);CHECK(longrun.workout_action(2));CHECK(longrun.encode(record,sizeof record,&rev));
 std::puts("PASS matched checksum/date/GGA RMC, permission, distance, rejection, pause/gap, expiry, health opt-in, sleep overlap, CRC, route compaction");return 0;
}
