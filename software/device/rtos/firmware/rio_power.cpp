#include "rio_power.h"
#include <algorithm>
bool rio_power_init(RioPowerController* p,const RioPowerConfig& c,uint32_t now){
 if(!p||c.dim_after_ms<1000||c.aod_after_ms<c.dim_after_ms||c.off_after_ms<c.aod_after_ms||c.off_after_ms>3600000u||c.dim_pct<5||c.dim_pct>100||c.aod_pct<1||c.aod_pct>c.dim_pct)return false;
 *p=RioPowerController{};p->config=c;p->last_tick=p->last_input=now;p->initialized=true;return true;
}
RioPowerDecision rio_power_tick(RioPowerController* p,uint32_t now,bool input,bool critical,uint8_t bright){
 bright=std::clamp<uint8_t>(bright,1,100);if(!p||!p->initialized)return {RioDisplayMode::Active,bright,true};
 uint32_t elapsed=now-p->last_tick;p->last_tick=now;
 switch(p->mode){case RioDisplayMode::Active:p->stats.active_ms+=elapsed;break;case RioDisplayMode::Dim:p->stats.dim_ms+=elapsed;break;case RioDisplayMode::Aod:p->stats.aod_ms+=elapsed;break;case RioDisplayMode::Off:p->stats.off_ms+=elapsed;break;}
 if(input||critical)p->last_input=now;uint32_t idle=now-p->last_input;
 p->mode=idle>=p->config.off_after_ms?RioDisplayMode::Off:idle>=p->config.aod_after_ms?(p->config.aod_enabled?RioDisplayMode::Aod:RioDisplayMode::Off):idle>=p->config.dim_after_ms?RioDisplayMode::Dim:RioDisplayMode::Active;
 uint8_t level=p->mode==RioDisplayMode::Active?bright:p->mode==RioDisplayMode::Dim?std::min(bright,p->config.dim_pct):p->mode==RioDisplayMode::Aod?std::min(bright,p->config.aod_pct):0;return {p->mode,level,p->mode!=RioDisplayMode::Off};
}
void rio_power_meter(RioPowerController* p,uint32_t now,bool valid,uint16_t mv,uint16_t ma){
 if(!p||!p->initialized)return;if(!valid||mv<2500||mv>5500||ma>3000){if(p->meter_initialized)p->stats.gap_intervals++;p->meter_initialized=false;return;}
 if(p->meter_initialized){uint32_t dt=now-p->last_meter;if(dt>0&&dt<=5000){uint64_t e=(uint64_t(p->last_mv)*p->last_ma+uint64_t(mv)*ma)*dt+p->uwh_numer_remainder;uint64_t q=(uint64_t(p->last_ma)+ma)*1000u*dt+p->uah_numer_remainder;p->stats.measured_uwh+=e/7200000u;p->uwh_numer_remainder=e%7200000u;p->stats.measured_uah+=q/7200000u;p->uah_numer_remainder=q%7200000u;p->stats.valid_intervals++;}else if(dt>5000)p->stats.gap_intervals++;}
 p->meter_initialized=true;p->last_meter=now;p->last_mv=mv;p->last_ma=ma;
}
bool rio_power_sleep_allowed(const RioSleepGate& g){return g.physical_confirm&&g.workers_drained&&g.peripherals_quiescent&&g.network_disconnected&&g.alarm_wake_checked&&!g.ota_pending&&(g.timer_us==0||(g.timer_us>=1000000ull&&g.timer_us<=7ull*24*3600*1000000));}
