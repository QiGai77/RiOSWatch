#include "rio_fitness.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace rio_fitness {
namespace {
constexpr int64_t MIN_UTC=1577836800LL,MAX_UTC=4102444799LL;
constexpr uint32_t TTL=5000,HEALTH_INTERVAL=900,MAX_SESSION=86400;
constexpr double DEG=0.01745329251994329577,EARTH=6371008.8;
constexpr size_t HEAD=20,SUM=40,PT=13,HR=18,SL=12,DATA=HEAD+RIO_FITNESS_ROUTES*(SUM+PT*RIO_FITNESS_POINTS)+RIO_FITNESS_HEALTH*HR+RIO_FITNESS_SLEEP*SL;
static_assert(DATA<RIO_FITNESS_RECORD_BYTES-4,"size");
bool time_ok(int64_t t){return t>=MIN_UTC&&t<=MAX_UTC;}
bool coords(int32_t lat,int32_t lon){return lat>=-90000000&&lat<=90000000&&lon>=-180000000&&lon<=180000000;}
double max_speed(RioWorkoutType m){return m==RIO_WORKOUT_WALK?5:m==RIO_WORKOUT_RUN?15:40;}
bool speed_ok(RioWorkoutType m,double x){return std::isfinite(x)&&x>=0&&x<=max_speed(m);}
uint16_t inc(uint16_t x){return x==UINT16_MAX?x:x+1;}
bool num(const char*s,double& n){if(!s||!*s)return false;bool dot=false,digit=false;for(auto p=s;*p;p++)if(*p>='0'&&*p<='9')digit=true;else if(*p=='.'&&!dot)dot=true;else return false;if(!digit)return false;char*e=nullptr;n=std::strtod(s,&e);return e&&!*e&&std::isfinite(n);}
bool uintv(const char*s,unsigned hi,unsigned& n){if(!s||!*s)return false;n=0;for(auto*p=s;*p;p++){if(*p<'0'||*p>'9'||n>hi/10)return false;n=n*10+unsigned(*p-'0');if(n>hi)return false;}return true;}
bool dig2(const char*s,unsigned& n){if(s[0]<'0'||s[0]>'9'||s[1]<'0'||s[1]>'9')return false;n=unsigned(s[0]-'0')*10+unsigned(s[1]-'0');return true;}
bool tod(const char*s,uint32_t& sec){if(!s||strlen(s)<6)return false;unsigned h,m,v;if(!dig2(s,h)||!dig2(s+2,m)||!dig2(s+4,v)||h>23||m>59||v>59)return false;if(s[6]){if(s[6]!='.'||!s[7])return false;for(auto*p=s+7;*p;p++)if(*p<'0'||*p>'9')return false;}sec=h*3600+m*60+v;return true;}
bool leap(unsigned y){return y%4==0&&(y%100!=0||y%400==0);}
bool date(const char*s,uint32_t sec,int64_t& utc){if(!s||strlen(s)!=6)return false;unsigned d,m,y;if(!dig2(s,d)||!dig2(s+2,m)||!dig2(s+4,y)||y<20||m<1||m>12)return false;y+=2000;constexpr unsigned dm[]={31,28,31,30,31,30,31,31,30,31,30,31};if(d<1||d>dm[m-1]+(m==2&&leap(y)))return false;uint32_t days=0;for(unsigned i=1970;i<y;i++)days+=365+leap(i);for(unsigned i=1;i<m;i++)days+=dm[i-1]+(i==2&&leap(y));utc=int64_t(days+d-1)*86400+sec;return time_ok(utc);}
bool coord(const char*s,const char*dir,bool lat,int32_t& out){if(!s||!dir||strlen(dir)!=1)return false;size_t n=lat?2:3,len=strlen(s);if(len<n+2||len>n+10)return false;for(size_t i=0;i<n+2;i++)if(s[i]<'0'||s[i]>'9')return false;if(s[n+2]&&s[n+2]!='.')return false;unsigned deg=0;for(size_t i=0;i<n;i++)deg=deg*10+unsigned(s[i]-'0');double min;if(!num(s+n,min)||min>=60)return false;unsigned max=lat?90:180;if(deg>max||(deg==max&&min>0))return false;if(lat?(dir[0]!='N'&&dir[0]!='S'):(dir[0]!='E'&&dir[0]!='W'))return false;out=int32_t(std::llround((deg+min/60)*1e6));if(dir[0]=='S'||dir[0]=='W')out=-out;return true;}
int hex(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:c>='a'&&c<='f'?c-'a'+10:-1;}
uint16_t u16(const uint8_t*b){return b[0]|uint16_t(b[1])<<8;}void p16(uint8_t*b,uint16_t n){b[0]=n;b[1]=n>>8;}uint32_t u32(const uint8_t*b){return rio_daily::get32(b);}void p32(uint8_t*b,uint32_t n){rio_daily::put32(b,n);}int32_t i32(uint32_t x){return int32_t(x<=INT32_MAX?int64_t(x):int64_t(x)-4294967296LL);}
bool zeros(const uint8_t*b,size_t n){for(size_t i=0;i<n;i++)if(b[i])return false;return true;}
bool summary_ok(const RioWorkoutSummary&s){return s.id&&s.type>=1&&s.type<=3&&s.source<=2&&s.active_seconds<=MAX_SESSION&&s.distance_cm<=345600000u&&s.points<=RIO_FITNESS_POINTS&&s.route_interval_s>=5&&s.route_interval_s<=300&&((!s.start_utc&&!s.end_utc)||(time_ok(s.start_utc)&&time_ok(s.end_utc)&&s.end_utc>=s.start_utc))&&(!s.distance_cm||s.distance_valid)&&(!s.steps||s.steps_valid)&&s.steps<=1000000u&&(!s.points||s.source)&&(!s.distance_valid||s.source);}
void write_sum(uint8_t*b,const RioWorkoutSummary&s){p32(b,s.id);p32(b+4,s.start_utc);p32(b+8,s.end_utc);p32(b+12,s.active_seconds);p32(b+16,s.distance_cm);p32(b+20,s.steps);p16(b+24,s.points);p16(b+26,s.rejected_fixes);p16(b+28,s.gaps);p16(b+30,s.route_interval_s);b[32]=s.type;b[33]=s.source;b[34]=uint8_t(s.distance_valid)|(uint8_t(s.steps_valid)<<1)|(uint8_t(s.route_reduced)<<2);}
RioWorkoutSummary read_sum(const uint8_t*b){return {u32(b),u32(b+4),u32(b+8),u32(b+12),u32(b+16),u32(b+20),u16(b+24),u16(b+26),u16(b+28),u16(b+30),b[32],b[33],bool(b[34]&1),bool(b[34]&2),bool(b[34]&4)};}
void write_pt(uint8_t*b,const RioRoutePoint&p){p32(b,uint32_t(p.lat_e6));p32(b+4,uint32_t(p.lon_e6));p32(b+8,p.utc_seconds);b[12]=p.break_before;}
RioRoutePoint read_pt(const uint8_t*b){return {i32(u32(b)),i32(u32(b+4)),u32(b+8),bool(b[12])};}
bool health_ok(const RioHealthRecord&h){return time_ok(h.utc_seconds)&&h.offset_minutes>=-840&&h.offset_minutes<=840&&h.mask&&!(h.mask&~(RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS))&&((h.mask&RIO_SENSOR_HEART)?h.heart_tenths>=200&&h.heart_tenths<=2500:!h.heart_tenths)&&((h.mask&RIO_SENSOR_SPO2)?h.spo2_tenths>=500&&h.spo2_tenths<=1000:!h.spo2_tenths)&&((h.mask&RIO_SENSOR_STEPS)?h.steps_today<=1000000u:!h.steps_today);}
void write_hr(uint8_t*b,const RioHealthRecord&h){p32(b,h.utc_seconds);p32(b+4,h.steps_today);p16(b+8,uint16_t(h.offset_minutes));p16(b+10,h.mask);p16(b+12,h.heart_tenths);p16(b+14,h.spo2_tenths);}
RioHealthRecord read_hr(const uint8_t*b){int32_t off=u16(b+8);if(off>32767)off-=65536;return {u32(b),u32(b+4),int16_t(off),u16(b+10),u16(b+12),u16(b+14)};}
bool sleep_ok(const RioSleepInterval&s){return time_ok(s.start_utc)&&time_ok(s.end_utc)&&s.end_utc>s.start_utc&&s.end_utc-s.start_utc<=16*3600&&s.stage<=RIO_SLEEP_REM&&s.quality_pct<=100&&(s.stage==RIO_SLEEP_UNKNOWN||s.quality_pct>=70);}
void write_sl(uint8_t*b,const RioSleepInterval&s){p32(b,s.start_utc);p32(b+4,s.end_utc);b[8]=s.stage;b[9]=s.quality_pct;}
RioSleepInterval read_sl(const uint8_t*b){return {u32(b),u32(b+4),b[8],b[9]};}
}
bool valid_fix(const RioGpsFix&f){return coords(f.lat_e6,f.lon_e6)&&time_ok(f.utc_seconds)&&f.satellites>=4&&f.satellites<=99&&f.hdop_centi>0&&f.hdop_centi<=600&&(f.speed_valid?f.speed_cms<=10000:!f.speed_cms);}
double distance_m(const RioGpsFix&a,const RioGpsFix&b){double l1=a.lat_e6*1e-6*DEG,l2=b.lat_e6*1e-6*DEG,dl=(l2-l1)/2,dn=double(int64_t(b.lon_e6)-a.lon_e6)*1e-6*DEG/2;double t=sin(dl)*sin(dl)+cos(l1)*cos(l2)*sin(dn)*sin(dn);return 2*EARTH*asin(sqrt(std::clamp(t,0.,1.)));}
void NmeaParser::reset(){r={};g={};emitted=0;}
bool NmeaParser::feed(const char*line,size_t len,RioGpsFix&out){
 if(!line||len<10||len>128)return false;while(len&&(line[len-1]=='\r'||line[len-1]=='\n'))--len;if(len<10||line[0]!='$'||line[len-3]!='*'||memchr(line,0,len))return false;
 int hi=hex(line[len-2]),lo=hex(line[len-1]);if(hi<0||lo<0)return false;uint8_t sum=0;for(size_t i=1;i<len-3;i++){if(line[i]<32||line[i]>'~'||line[i]=='*')return false;sum^=uint8_t(line[i]);}if(sum!=uint8_t(hi*16+lo))return false;
 char b[129]{};memcpy(b,line+1,len-4);char*f[24]{};size_t n=1;f[0]=b;for(auto*p=b;*p;p++)if(*p==','){if(n>=24)return false;*p=0;f[n++]=p+1;}
 if(strlen(f[0])!=5)return false;const char*k=f[0]+2;
 if(!strcmp(k,"RMC")){r.valid=false;if(n<10||strcmp(f[2],"A")||!tod(f[1],r.second))return false;RioGpsFix x{};if(!date(f[9],r.second,x.utc_seconds)||!coord(f[3],f[4],true,x.lat_e6)||!coord(f[5],f[6],false,x.lon_e6))return false;if(*f[7]){double knots;if(!num(f[7],knots)||knots>194.38)return false;x.speed_cms=uint16_t(std::llround(knots*51.444444));x.speed_valid=true;}r.fix=x;r.valid=true;}
 else if(!strcmp(k,"GGA")){g.valid=false;if(n<9||!tod(f[1],g.second))return false;RioGpsFix x{};unsigned quality,sats;double hdop;if(!coord(f[2],f[3],true,x.lat_e6)||!coord(f[4],f[5],false,x.lon_e6)||!uintv(f[6],8,quality)||(quality!=1&&quality!=2&&quality!=4&&quality!=5)||!uintv(f[7],99,sats)||sats<4||!num(f[8],hdop)||hdop<=0||hdop>6)return false;x.satellites=sats;x.hdop_centi=uint16_t(std::llround(hdop*100));g.fix=x;g.valid=true;}
 else return false;
 if(!r.valid||!g.valid||r.second!=g.second||r.fix.utc_seconds<=emitted||distance_m(r.fix,g.fix)>35)return false;
 auto x=r.fix;x.hdop_centi=g.fix.hdop_centi;x.satellites=g.fix.satellites;if(!valid_fix(x))return false;emitted=x.utc_seconds;r.valid=g.valid=false;out=x;return true;
}
bool valid_record(const uint8_t*b,size_t n){
 if(!b||n!=RIO_FITNESS_RECORD_BYTES||memcmp(b,"RFT3",4)||u32(b+n-4)!=rio_daily::crc32(b,n-4)||!zeros(b+15,5)||!zeros(b+DATA,n-4-DATA))return false;
 auto rev=u32(b+4),next=u32(b+8);unsigned wc=b[12],hc=b[13],sc=b[14];if(wc>RIO_FITNESS_ROUTES||hc>RIO_FITNESS_HEALTH||sc>RIO_FITNESS_SLEEP||!next||rev==UINT32_MAX||(!rev&&(wc||hc||sc)))return false;
 size_t off=HEAD;uint32_t prev_id=UINT32_MAX;
 for(unsigned i=0;i<RIO_FITNESS_ROUTES;i++){if(i>=wc){if(!zeros(b+off,SUM+PT*RIO_FITNESS_POINTS))return false;off+=SUM+PT*RIO_FITNESS_POINTS;continue;}auto s=read_sum(b+off);if(!summary_ok(s)||s.id>=next||s.id>=prev_id||(b[off+34]&~7)||!zeros(b+off+35,5))return false;prev_id=s.id;off+=SUM;uint32_t prev=0;for(unsigned j=0;j<RIO_FITNESS_POINTS;j++,off+=PT){if(j>=s.points){if(!zeros(b+off,PT))return false;continue;}auto p=read_pt(b+off);if(!coords(p.lat_e6,p.lon_e6)||!time_ok(p.utc_seconds)||(j&&p.utc_seconds<=prev)||b[off+12]>1||(!j&&!p.break_before))return false;prev=p.utc_seconds;}}
 uint32_t prev=0;for(unsigned i=0;i<RIO_FITNESS_HEALTH;i++,off+=HR){if(i>=hc){if(!zeros(b+off,HR))return false;continue;}auto h=read_hr(b+off);if(!health_ok(h)||h.utc_seconds<=prev||!zeros(b+off+16,2))return false;prev=h.utc_seconds;}
 prev=0;for(unsigned i=0;i<RIO_FITNESS_SLEEP;i++,off+=SL){if(i>=sc){if(!zeros(b+off,SL))return false;continue;}auto x=read_sl(b+off);if(!sleep_ok(x)||x.start_utc<prev||!zeros(b+off+10,2))return false;prev=x.end_utc;}
 return off==DATA;
}
void Fitness::status(const char*s){snprintf(v.status,sizeof v.status,"%s",s?s:"");}
void Fitness::init(){memset(history,0,sizeof history);memset(&active,0,sizeof active);memset(health,0,sizeof health);memset(sleep,0,sizeof sleep);v={};revision_=0;next_id=1;gps_generation=1;elapsed_ms=0;gps_age=last_health=steps_day=step_base=step_latest=0;gps_seen=anchor_valid=step_base_valid=step_invalid=local_clock_valid=false;pending_break=true;last_fix={};anchor={};watch_utc=0;tz=0;v.mode=RIO_WORKOUT_WALK;status("Select source, then Start");}
void Fitness::invalidate_gps(){if(gps_generation<UINT32_MAX)++gps_generation;}
void Fitness::bump(){if(revision_!=UINT32_MAX)++revision_;else v.storage_error=true;}
void Fitness::refresh(){v.current=active.s;v.history=v.workout_count&&v.history_index<v.workout_count?history[v.history_index].s:RioWorkoutSummary{};v.health_latest=v.health_count?health[v.health_count-1]:RioHealthRecord{};v.pace_valid=active.s.distance_valid&&active.s.distance_cm>=2000&&active.s.active_seconds;uint64_t p=v.pace_valid?uint64_t(active.s.active_seconds)*100000/active.s.distance_cm:0;v.pace_valid=v.pace_valid&&p&&p<=35999;v.pace_sec_km=v.pace_valid?uint32_t(p):0;update_sleep();}
void Fitness::clock(bool valid,int64_t utc,int16_t offset){local_clock_valid=valid&&time_ok(utc)&&offset>=-840&&offset<=840;watch_utc=local_clock_valid?utc:0;tz=local_clock_valid?offset:0;update_sleep();}
void Fitness::update_sleep(){v.sleep_valid=false;v.sleep_seconds_24h=0;if(!local_clock_valid)return;int64_t begin=watch_utc-86400;for(unsigned i=0;i<v.sleep_count;i++){auto&s=sleep[i];if(s.stage==RIO_SLEEP_UNKNOWN||s.quality_pct<70||s.end_utc<=begin||s.start_utc>=watch_utc)continue;v.sleep_valid=true;if(s.stage!=RIO_SLEEP_AWAKE)v.sleep_seconds_24h+=uint32_t(std::max<int64_t>(0,std::min<int64_t>(s.end_utc,watch_utc)-std::max<int64_t>(s.start_utc,begin)));}}
void Fitness::gap(){if(anchor_valid||v.fix_valid)active.s.gaps=inc(active.s.gaps);anchor_valid=false;v.fix_valid=v.speed_valid=false;v.speed_cms=0;pending_break=true;}
void Fitness::set_sources(uint8_t mask){v.sources=mask&3;if(v.selected!=RIO_GPS_NONE&&!(v.sources&uint8_t(v.selected))){if(v.state==RIO_WORKOUT_RUNNING){gap();invalidate_gps();v.state=RIO_WORKOUT_PAUSED;status("GPS source lost - paused");}if(v.state==RIO_WORKOUT_IDLE)v.selected=RIO_GPS_NONE;}refresh();}
RioGpsSource Fitness::requested_gps()const{return gps_generation!=UINT32_MAX&&v.state==RIO_WORKOUT_RUNNING&&(v.sources&uint8_t(v.selected))?v.selected:RIO_GPS_NONE;}
void Fitness::add_point(const RioGpsFix&f,bool force){auto&s=active.s;unsigned n=s.points;if(n&&f.utc_seconds<=active.points[n-1].utc_seconds)return;if(n&&!force&&!pending_break&&f.utc_seconds-active.points[n-1].utc_seconds<s.route_interval_s)return;
 if(n>=RIO_FITNESS_POINTS){unsigned j=1;for(unsigned i=2;i<n;i+=2){auto p=active.points[i];p.break_before=p.break_before||active.points[i-1].break_before;active.points[j++]=p;}if((n-1)%2)active.points[j++]=active.points[n-1];n=s.points=uint16_t(j);s.route_interval_s=uint16_t(std::min<unsigned>(300,s.route_interval_s*2));s.route_reduced=true;}
 active.points[n]={f.lat_e6,f.lon_e6,uint32_t(f.utc_seconds),pending_break||!n};s.points=uint16_t(n+1);pending_break=false;}
bool Fitness::submit_gps(RioGpsSource source,const RioGpsFix*f){
 if(source==RIO_GPS_NONE||source!=requested_gps())return false;if(!f){gap();status("GPS unavailable");refresh();return true;}auto&x=*f;
 if(!valid_fix(x)||(x.speed_valid&&!speed_ok(v.mode,x.speed_cms/100.))||(local_clock_valid&&std::llabs(watch_utc-x.utc_seconds)>15)||(gps_seen&&x.utc_seconds<=last_fix.utc_seconds)){active.s.rejected_fixes=inc(active.s.rejected_fixes);refresh();return false;}
 if(gps_seen&&v.fix_valid){int64_t dt=x.utc_seconds-last_fix.utc_seconds;if(dt>10||gps_age>=TTL)gap();else if(distance_m(last_fix,x)>std::max(20.,dt*max_speed(v.mode)+8)){active.s.rejected_fixes=inc(active.s.rejected_fixes);gap();last_fix=x;refresh();return false;}}
 if(anchor_valid){int64_t dt=x.utc_seconds-anchor.utc_seconds;double d=distance_m(anchor,x);if(dt>30)anchor=x;else if(dt>0){active.s.distance_valid=true;if(d>=4&&speed_ok(v.mode,d/dt)){active.s.distance_cm=uint32_t(std::min<uint64_t>(345600000u,uint64_t(active.s.distance_cm)+uint64_t(llround(d*100))));anchor=x;}}}
 else {anchor=x;anchor_valid=true;}
 if(x.speed_valid){v.speed_valid=true;v.speed_cms=x.speed_cms;}else if(gps_seen&&v.fix_valid){double speed=distance_m(last_fix,x)/(x.utc_seconds-last_fix.utc_seconds);v.speed_valid=speed_ok(v.mode,speed);v.speed_cms=v.speed_valid?uint16_t(llround(speed*100)):0;}else {v.speed_valid=false;v.speed_cms=0;}
 last_fix=x;gps_age=0;gps_seen=true;v.fix_valid=true;add_point(x,false);status("Recording GPS");refresh();return true;
}
bool Fitness::tick(uint32_t dt){bool changed=false;if(v.state==RIO_WORKOUT_RUNNING){uint32_t before=active.s.active_seconds;elapsed_ms=std::min<uint64_t>(uint64_t(MAX_SESSION)*1000,elapsed_ms+dt);active.s.active_seconds=uint32_t(elapsed_ms/1000);changed=before!=active.s.active_seconds;if(v.fix_valid){gps_age=uint32_t(std::min<uint64_t>(UINT32_MAX,uint64_t(gps_age)+dt));if(gps_age>=TTL){gap();status("GPS signal lost");changed=true;}}if(active.s.active_seconds>=MAX_SESSION){finish();status("24h limit - workout ended");changed=true;}}if(changed)refresh();return changed;}
void Fitness::observe(const RioLocalSensors*p){auto s=p?rio_daily::sanitize(*p):RioLocalSensors{};
 if(v.state==RIO_WORKOUT_RUNNING&&local_clock_valid&&(s.valid&RIO_SENSOR_STEPS)){
 uint32_t day=uint32_t((watch_utc+int64_t(tz)*60)/86400);if(!step_base_valid&&!step_invalid){step_base_valid=true;steps_day=day;step_base=step_latest=s.steps_today;active.s.steps_valid=true;}else if(step_base_valid&&!step_invalid){if(day!=steps_day||s.steps_today<step_latest){step_invalid=true;active.s.steps_valid=false;active.s.steps=0;}else{step_latest=s.steps_today;active.s.steps=step_latest-step_base;}}}
 if(!v.health_logging||!local_clock_valid||revision_>=UINT32_MAX-1){refresh();return;}uint16_t mask=s.valid&(RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS);if(!mask){refresh();return;}uint32_t now=uint32_t(watch_utc);if(last_health&&(now<=last_health||now-last_health<HEALTH_INTERVAL)){refresh();return;}
 RioHealthRecord h{};h.utc_seconds=now;h.offset_minutes=tz;h.mask=mask;if(mask&RIO_SENSOR_HEART)h.heart_tenths=uint16_t(llround(s.heart_bpm*10));if(mask&RIO_SENSOR_SPO2)h.spo2_tenths=uint16_t(llround(s.spo2_pct*10));if(mask&RIO_SENSOR_STEPS)h.steps_today=s.steps_today;
 if(health_ok(h)){if(v.health_count==RIO_FITNESS_HEALTH){memmove(health,health+1,(RIO_FITNESS_HEALTH-1)*sizeof(*health));--v.health_count;}health[v.health_count++]=h;last_health=now;bump();}refresh();}
bool Fitness::submit_sleep(const RioSleepInterval*s){if(!v.health_logging||!local_clock_valid||revision_>=UINT32_MAX-1||!s||!sleep_ok(*s)||s->end_utc>watch_utc+60||s->start_utc<watch_utc-7*86400||(v.sleep_count&&s->start_utc<sleep[v.sleep_count-1].end_utc))return false;if(v.sleep_count==RIO_FITNESS_SLEEP){memmove(sleep,sleep+1,(RIO_FITNESS_SLEEP-1)*sizeof(*sleep));--v.sleep_count;}sleep[v.sleep_count++]=*s;bump();refresh();return true;}
void Fitness::finish(){if(v.state==RIO_WORKOUT_IDLE)return;if(gps_seen&&v.fix_valid)add_point(last_fix,true);if(!active.s.start_utc||!local_clock_valid||watch_utc<active.s.start_utc)active.s.start_utc=active.s.end_utc=0;else active.s.end_utc=uint32_t(watch_utc);
 if(active.s.active_seconds||active.s.points){unsigned count=std::min<unsigned>(RIO_FITNESS_ROUTES,v.workout_count+1);if(count>1)memmove(history+1,history,(count-1)*sizeof(*history));history[0]=active;v.workout_count=uint8_t(count);v.history_index=0;bump();}v.state=RIO_WORKOUT_IDLE;invalidate_gps();gap();gps_seen=false;status(v.storage_available&&!v.storage_error?"Workout ready to save":"Workout kept in memory");refresh();}
bool Fitness::workout_action(unsigned op){switch(op){
 case 1:if(v.state==RIO_WORKOUT_IDLE){if(v.history_open||next_id==UINT32_MAX||revision_>=UINT32_MAX-1||gps_generation>=UINT32_MAX-1||(v.selected!=RIO_GPS_NONE&&!(v.sources&uint8_t(v.selected))))return false;memset(&active,0,sizeof active);elapsed_ms=0;gps_seen=anchor_valid=step_base_valid=step_invalid=false;pending_break=true;last_fix={};anchor={};gps_age=0;v.fix_valid=v.speed_valid=false;active.s.id=next_id++;active.s.type=v.mode;active.s.source=v.selected;active.s.start_utc=local_clock_valid?uint32_t(watch_utc):0;active.s.route_interval_s=5;invalidate_gps();v.state=RIO_WORKOUT_RUNNING;status(v.selected==RIO_GPS_NONE?"Indoor / no GPS":"Waiting for GPS");}
 else if(v.state==RIO_WORKOUT_RUNNING){if(v.fix_valid)add_point(last_fix,true);gap();invalidate_gps();v.state=RIO_WORKOUT_PAUSED;status("Paused");}
 else {if(gps_generation>=UINT32_MAX-1||(v.selected!=RIO_GPS_NONE&&!(v.sources&uint8_t(v.selected))))return false;invalidate_gps();v.state=RIO_WORKOUT_RUNNING;step_invalid=true;active.s.steps=0;active.s.steps_valid=false;gps_seen=false;status(v.selected==RIO_GPS_NONE?"Indoor / no GPS":"Waiting for GPS");}break;
 case 2:if(v.state==RIO_WORKOUT_IDLE)return false;finish();break;
 case 3:if(v.state!=RIO_WORKOUT_IDLE||v.history_open)return false;if(v.selected==RIO_GPS_NONE)v.selected=(v.sources&RIO_GPS_LOCAL)?RIO_GPS_LOCAL:(v.sources&RIO_GPS_PAIRED)?RIO_GPS_PAIRED:RIO_GPS_NONE;else if(v.selected==RIO_GPS_LOCAL&&(v.sources&RIO_GPS_PAIRED))v.selected=RIO_GPS_PAIRED;else v.selected=RIO_GPS_NONE;status(v.selected==RIO_GPS_NONE?"Indoor / no GPS":"GPS starts with workout");break;
 case 4:if(v.state!=RIO_WORKOUT_IDLE||v.history_open)return false;v.mode=RioWorkoutType(v.mode==RIO_WORKOUT_CYCLE?RIO_WORKOUT_WALK:unsigned(v.mode)+1);break;
 case 5:if(v.state!=RIO_WORKOUT_IDLE)return false;v.history_open=!v.history_open;break;
 case 6:if(!v.history_open||v.history_index+1>=v.workout_count)return false;++v.history_index;break;
 case 7:if(!v.history_open||!v.history_index)return false;--v.history_index;break;
 default:return false;}refresh();return true;}
bool Fitness::health_action(unsigned op){switch(op){case 1:if(!v.health_logging&&revision_>=UINT32_MAX-1)return false;v.health_logging=!v.health_logging;v.clear_confirm=false;status(v.health_logging?"Health recording enabled":"Health recording disabled");break;
 case 2:if(v.state!=RIO_WORKOUT_IDLE)return false;v.clear_confirm=true;break;
 case 3:if(!v.clear_confirm||v.state!=RIO_WORKOUT_IDLE||revision_>=UINT32_MAX-1)return false;v.clear_confirm=false;v.health_logging=false;v.workout_count=v.health_count=v.sleep_count=v.history_index=0;last_health=0;memset(history,0,sizeof history);memset(health,0,sizeof health);memset(sleep,0,sizeof sleep);memset(&active,0,sizeof active);bump();status("Local fitness history cleared");break;
 case 4:v.clear_confirm=false;break;default:return false;}refresh();return true;}
size_t Fitness::copy_route(RioRoutePoint*out,size_t cap)const{const Workout*w=v.history_open?(v.workout_count?history+v.history_index:nullptr):&active;if(!w||!out||!cap)return 0;size_t n=std::min<size_t>(cap,w->s.points);memcpy(out,w->points,n*sizeof(*out));return n;}
void Fitness::storage_status(bool available,bool error){v.storage_available=available;v.storage_error=error;}
bool Fitness::encode(uint8_t*b,size_t n,uint32_t*rev)const{if(!b||n!=RIO_FITNESS_RECORD_BYTES)return false;memset(b,0,n);memcpy(b,"RFT3",4);p32(b+4,revision_);p32(b+8,next_id);b[12]=v.workout_count;b[13]=v.health_count;b[14]=v.sleep_count;size_t off=HEAD;for(unsigned i=0;i<RIO_FITNESS_ROUTES;i++){if(i<v.workout_count)write_sum(b+off,history[i].s);off+=SUM;for(unsigned j=0;j<RIO_FITNESS_POINTS;j++,off+=PT)if(i<v.workout_count&&j<history[i].s.points)write_pt(b+off,history[i].points[j]);}for(unsigned i=0;i<RIO_FITNESS_HEALTH;i++,off+=HR)if(i<v.health_count)write_hr(b+off,health[i]);for(unsigned i=0;i<RIO_FITNESS_SLEEP;i++,off+=SL)if(i<v.sleep_count)write_sl(b+off,sleep[i]);p32(b+n-4,rio_daily::crc32(b,n-4));if(rev)*rev=revision_;return valid_record(b,n);}
bool Fitness::restore(const uint8_t*b,size_t n){if(v.state!=RIO_WORKOUT_IDLE||revision_||!valid_record(b,n))return false;revision_=u32(b+4);next_id=u32(b+8);v.workout_count=b[12];v.health_count=b[13];v.sleep_count=b[14];size_t off=HEAD;for(unsigned i=0;i<RIO_FITNESS_ROUTES;i++){if(i<v.workout_count)history[i].s=read_sum(b+off);off+=SUM;for(unsigned j=0;j<RIO_FITNESS_POINTS;j++,off+=PT)if(i<v.workout_count&&j<history[i].s.points)history[i].points[j]=read_pt(b+off);}for(unsigned i=0;i<RIO_FITNESS_HEALTH;i++,off+=HR)if(i<v.health_count)health[i]=read_hr(b+off);for(unsigned i=0;i<RIO_FITNESS_SLEEP;i++,off+=SL)if(i<v.sleep_count)sleep[i]=read_sl(b+off);last_health=v.health_count?health[v.health_count-1].utc_seconds:0;v.health_logging=false;v.history_index=0;refresh();return true;}
}
