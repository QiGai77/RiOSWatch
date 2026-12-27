#include "rio_power.h"
#include <cassert>
#include <cstdio>
int main(){RioPowerController p{};RioPowerConfig c{};c.aod_enabled=true;assert(rio_power_init(&p,c,UINT32_MAX-20000));
 auto get=[&](uint32_t t,bool input=false,bool critical=false){return rio_power_tick(&p,UINT32_MAX-20000u+t,input,critical,80);};
 assert(get(100).mode==RioDisplayMode::Active);assert(get(16000).mode==RioDisplayMode::Dim);assert(get(31000).mode==RioDisplayMode::Aod&&get(31001).brightness_pct==8);assert(get(121000).mode==RioDisplayMode::Off);assert(get(121001,true).mode==RioDisplayMode::Active);assert(get(300000,false,true).mode==RioDisplayMode::Active);
 rio_power_meter(&p,0,true,3800,100);rio_power_meter(&p,3600,true,3800,100);assert(p.stats.measured_uwh==380&&p.stats.measured_uah==100);
 rio_power_meter(&p,10000,true,3800,100);assert(p.stats.gap_intervals==1&&p.stats.measured_uwh==380);rio_power_meter(&p,10001,false,3800,100);assert(p.stats.gap_intervals==2);
 RioSleepGate g{true,true,true,true,true,false,1000000};assert(rio_power_sleep_allowed(g));g.ota_pending=true;assert(!rio_power_sleep_allowed(g));g.ota_pending=false;g.network_disconnected=false;assert(!rio_power_sleep_allowed(g));g.network_disconnected=true;g.physical_confirm=false;assert(!rio_power_sleep_allowed(g));
 puts("PASS AOD/Dim/Off policy + wraparound; actual calibrated measurement integration/gap; explicit safe sleep gates");}
