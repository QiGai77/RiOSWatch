#include "rio_sensor_hub.h"
#include <cassert>
#include <cstdio>
bool battery(void*,RioAcquiredSensors* s){*s={};s->captured_ms=9990;s->quality_pct=99;s->measured.valid=RIO_SENSOR_BATTERY|RIO_SENSOR_ACCEL|RIO_SENSOR_HEART;s->measured.battery_pct=73;s->measured.accel_z_g=1;s->measured.heart_bpm=80;return true;}
bool ppg(void*,RioAcquiredSensors* s){*s={};s->captured_ms=9990;s->quality_pct=88;s->measured.valid=RIO_SENSOR_HEART|RIO_SENSOR_SPO2;s->measured.heart_bpm=72;s->measured.spo2_pct=98;return true;}
bool stale(void*,RioAcquiredSensors* s){*s={};s->captured_ms=70;s->quality_pct=100;s->measured.valid=RIO_SENSOR_STEPS;s->measured.steps_today=100;return true;}
int main(){RioSensorHubConfig c{};c.battery_imu=battery;c.ppg=ppg;c.pedometer=stale;RioLocalSensors out{};assert(rio_sensor_hub_read(c,10000,false,out));assert(out.valid==(RIO_SENSOR_BATTERY|RIO_SENSOR_ACCEL));assert(rio_sensor_hub_read(c,10000,true,out));assert(out.valid==(RIO_SENSOR_BATTERY|RIO_SENSOR_ACCEL|RIO_SENSOR_HEART|RIO_SENSOR_SPO2));c.ppg_min_quality_pct=95;assert(rio_sensor_hub_read(c,10000,true,out)&&!(out.valid&RIO_SENSOR_HEART));puts("PASS sensor hub: fresh measurements only, explicit PPG consent, quality and source filtering");}
