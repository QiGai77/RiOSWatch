#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define RIO_FITNESS_RECORD_BYTES 6144u
#define RIO_FITNESS_ROUTES 3u
#define RIO_FITNESS_POINTS 96u
#define RIO_FITNESS_HEALTH 96u
#define RIO_FITNESS_SLEEP 16u
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {RIO_GPS_NONE=0,RIO_GPS_LOCAL=1,RIO_GPS_PAIRED=2} RioGpsSource;
typedef enum {RIO_WORKOUT_WALK=1,RIO_WORKOUT_RUN=2,RIO_WORKOUT_CYCLE=3} RioWorkoutType;
typedef enum {RIO_WORKOUT_IDLE=0,RIO_WORKOUT_RUNNING=1,RIO_WORKOUT_PAUSED=2} RioWorkoutState;
typedef enum {RIO_SLEEP_UNKNOWN=0,RIO_SLEEP_AWAKE=1,RIO_SLEEP_ASLEEP=2,RIO_SLEEP_LIGHT=3,RIO_SLEEP_DEEP=4,RIO_SLEEP_REM=5} RioSleepStage;
typedef struct {int32_t lat_e6,lon_e6;int64_t utc_seconds;uint16_t hdop_centi,speed_cms;uint8_t satellites;bool speed_valid;} RioGpsFix;
typedef struct {int32_t lat_e6,lon_e6;uint32_t utc_seconds;bool break_before;} RioRoutePoint;
typedef struct {
 uint32_t id,start_utc,end_utc,active_seconds,distance_cm,steps;
 uint16_t points,rejected_fixes,gaps,route_interval_s;
 uint8_t type,source;bool distance_valid,steps_valid,route_reduced;
} RioWorkoutSummary;
typedef struct {uint32_t utc_seconds,steps_today;int16_t offset_minutes;uint16_t mask,heart_tenths,spo2_tenths;} RioHealthRecord;
typedef struct {uint32_t start_utc,end_utc;uint8_t stage,quality_pct;} RioSleepInterval;
typedef struct {
 uint8_t sources;RioGpsSource selected;RioWorkoutType mode;RioWorkoutState state;
 bool fix_valid,speed_valid,pace_valid,history_open,health_logging,clear_confirm,storage_available,storage_error;
 uint16_t speed_cms;uint32_t pace_sec_km;RioWorkoutSummary current,history;
 uint8_t workout_count,history_index,health_count,sleep_count;RioHealthRecord health_latest;
 bool sleep_valid;uint32_t sleep_seconds_24h;char status[76];
} RioFitnessView;
#ifdef __cplusplus
}
#include "rio_daily.h"
namespace rio_fitness {
bool valid_fix(const RioGpsFix&);
double distance_m(const RioGpsFix&,const RioGpsFix&);
class NmeaParser {
 struct Part {bool valid;uint32_t second;RioGpsFix fix;};
 Part r{},g{};int64_t emitted=0;
public:
 void reset();
 bool feed(const char*,size_t,RioGpsFix&);
};
bool valid_record(const uint8_t*,size_t);
class Fitness {
 struct Workout {RioWorkoutSummary s{};RioRoutePoint points[RIO_FITNESS_POINTS]{};};
 Workout history[RIO_FITNESS_ROUTES]{},active{};
 RioHealthRecord health[RIO_FITNESS_HEALTH]{};RioSleepInterval sleep[RIO_FITNESS_SLEEP]{};
 RioFitnessView v{};
 uint32_t revision_=0,next_id=1,gps_generation=1;uint64_t elapsed_ms=0;
 uint32_t gps_age=0,last_health=0,steps_day=0,step_base=0,step_latest=0;
 bool gps_seen=false,anchor_valid=false,step_base_valid=false,step_invalid=false,local_clock_valid=false,pending_break=true;
 RioGpsFix last_fix{},anchor{};int64_t watch_utc=0;int16_t tz=0;
 void bump();void invalidate_gps();void refresh();void gap();void add_point(const RioGpsFix&,bool force);void finish();void status(const char*);void update_sleep();
public:
 void init();const RioFitnessView& view()const{return v;}uint32_t revision()const{return revision_;}
 void set_sources(uint8_t);RioGpsSource requested_gps()const;uint32_t requested_generation()const{return requested_gps()==RIO_GPS_NONE?0:gps_generation;}bool submit_gps(RioGpsSource,const RioGpsFix*);
 void clock(bool,int64_t,int16_t);bool tick(uint32_t);void observe(const RioLocalSensors*);bool submit_sleep(const RioSleepInterval*);
 bool workout_action(unsigned);bool health_action(unsigned);size_t copy_route(RioRoutePoint*,size_t)const;
 void storage_status(bool,bool);bool encode(uint8_t*,size_t,uint32_t*)const;bool restore(const uint8_t*,size_t);
};
}
#endif
