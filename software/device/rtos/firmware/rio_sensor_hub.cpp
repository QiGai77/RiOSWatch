#include "rio_sensor_hub.h"
bool rio_sensor_hub_read(const RioSensorHubConfig& c,uint32_t now,bool ppg_allowed,RioLocalSensors& out){
 out={};RioAcquiredSensors s{};auto get=[&](RioSensorAcquire f){s={};return f&&f(c.ctx,&s)&&now-s.captured_ms<=2000&&s.quality_pct<=100;};
 if(get(c.battery_imu)){auto v=rio_daily::sanitize(s.measured);out.valid|=v.valid&(RIO_SENSOR_BATTERY|RIO_SENSOR_CHARGING|RIO_SENSOR_ACCEL);out.battery_pct=v.battery_pct;out.charging=v.charging;out.accel_x_g=v.accel_x_g;out.accel_y_g=v.accel_y_g;out.accel_z_g=v.accel_z_g;}
 // PPG only from consented, calibrated driver; no inferred BPM/SpO2.
 bool ppg_policy=ppg_allowed&&c.ppg_min_quality_pct>=70&&c.ppg_min_quality_pct<=100;
 bool acquired=false;
 if(c.ppg_session){s={};acquired=c.ppg_session(c.ppg_session_ctx,now,ppg_policy,&s)&&now-s.captured_ms<=2000&&s.quality_pct<=100;}
 else if(ppg_policy)acquired=get(c.ppg);
 if(ppg_policy&&acquired&&s.quality_pct>=c.ppg_min_quality_pct){auto v=rio_daily::sanitize(s.measured);out.valid|=v.valid&(RIO_SENSOR_HEART|RIO_SENSOR_SPO2);out.heart_bpm=v.heart_bpm;out.spo2_pct=v.spo2_pct;}
 if(get(c.pedometer)){auto v=rio_daily::sanitize(s.measured);out.valid|=v.valid&RIO_SENSOR_STEPS;out.steps_today=v.steps_today;}
 if(get(c.mic_level)){auto v=rio_daily::sanitize(s.measured);out.valid|=v.valid&RIO_SENSOR_NOISE;out.noise_dbfs=v.noise_dbfs;}
 out=rio_daily::sanitize(out);return out.valid!=0;
}
