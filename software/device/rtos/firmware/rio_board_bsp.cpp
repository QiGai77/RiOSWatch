#include "rio_board_bsp.h"
#include <cmath>
#include <cstring>
namespace {
const int8_t quad[16]={0,-1,1,0,1,0,0,-1,-1,0,0,1,0,1,-1,0};
void emit(RioBoardEmit e,void* c,RioBoardEvent kind,int16_t value=0){if(e)e(c,{kind,value});}
bool send(RioBoardEmit e,void* c,RioBoardEvent kind,int16_t value){return e&&e(c,{kind,value});}
}
bool rio_board_conditioner_init(RioBoardConditioner* p,const RioBoardInputConfig& c){
 if(!p||c.debounce_ms<5||c.debounce_ms>100||c.crown_hold_ms<200||c.crown_hold_ms>2000||c.crown_hold_ms<=c.debounce_ms||
    c.wake_cooldown_ms<500||c.wake_cooldown_ms>10000||(c.edges_per_detent!=1&&c.edges_per_detent!=2&&c.edges_per_detent!=4)||
    (c.encoder_direction!=1&&c.encoder_direction!=-1)||c.raise_axis>2||(c.raise_sign!=1&&c.raise_sign!=-1))return false;
 *p=RioBoardConditioner{};p->config=c;return true;
}
void rio_board_conditioner_poll(RioBoardConditioner* p,const RioRawInput& r,uint32_t now,RioBoardEmit e,void* c){
 if(!p||!e)return;const bool raw[3]={r.crown_down,r.plus_down,r.minus_down};const uint8_t ab=(r.encoder_a?2:0)|(r.encoder_b?1:0);
 if(!p->initialized){
  p->initialized=true;p->encoder=ab;p->last_wake=now-p->config.wake_cooldown_ms;
  // Held BOOT/crown at boot must not start talk, click, or an action on release.
  for(int i=0;i<3;i++){p->raw[i]=p->stable[i]=raw[i];p->changed[i]=now;}
  p->ptt_blocked=raw[0];p->crown_at=now;
 }else{
  for(int i=0;i<3;i++){
   if(raw[i]!=p->raw[i]){p->raw[i]=raw[i];p->changed[i]=now;}
   if(raw[i]==p->stable[i]||now-p->changed[i]<p->config.debounce_ms)continue;
   p->stable[i]=raw[i];
   if(i==0){
    if(raw[i]){p->crown_at=now;p->held=false;p->ptt_blocked=false;emit(e,c,RioBoardEvent::Wake);}
    else{
     if(p->ptt_active){emit(e,c,RioBoardEvent::Ptt,0);p->ptt_active=false;}
     else if(!p->held&&!p->ptt_blocked)emit(e,c,RioBoardEvent::CrownClick);
     p->ptt_blocked=false;p->held=false;
    }
   }else if(raw[i]){
    emit(e,c,RioBoardEvent::Wake);
    if(i==2&&p->ptt_active){ // Minus stops a conversation in hardware, even with crown held.
     emit(e,c,RioBoardEvent::Minus);emit(e,c,RioBoardEvent::Ptt,0);p->ptt_active=false;p->ptt_blocked=true;
    }else emit(e,c,i==1?RioBoardEvent::Plus:RioBoardEvent::Minus);
   }
  }
  if(p->stable[0]&&!p->held&&!p->ptt_blocked&&now-p->crown_at>=p->config.crown_hold_ms){
   p->held=true;p->ptt_active=send(e,c,RioBoardEvent::Ptt,1);
  }
  if(ab!=p->encoder){
   if((ab^p->encoder)==3)p->accum=0;else p->accum+=quad[(p->encoder<<2)|ab]*p->config.encoder_direction;
   p->encoder=ab;
   if(p->accum>=p->config.edges_per_detent){p->accum=0;emit(e,c,RioBoardEvent::Wake);emit(e,c,RioBoardEvent::CrownTurn,1);}
   else if(p->accum<=-p->config.edges_per_detent){p->accum=0;emit(e,c,RioBoardEvent::Wake);emit(e,c,RioBoardEvent::CrownTurn,-1);}
  }
 }
 if(!r.motion_sample){if(p->motion_initialized&&now-p->last_motion>500){p->motion_initialized=false;p->above_count=0;p->raise_armed=false;}return;}
 if(!r.motion_valid||!std::isfinite(r.gx)||!std::isfinite(r.gy)||!std::isfinite(r.gz)){
  p->motion_initialized=false;p->above_count=0;p->raise_armed=false;return;
 }
 // Count distinct >=20ms sensor samples only. Do not synthesize absent motion.
 if(p->motion_initialized&&now-p->last_motion<20)return;
 if(p->motion_initialized&&now-p->last_motion>500){p->motion_initialized=false;p->above_count=0;p->raise_armed=false;}
 p->last_motion=now;p->motion_initialized=true;
 const float a[3]={r.gx,r.gy,r.gz};
 const float g2=r.gx*r.gx+r.gy*r.gy+r.gz*r.gz;
 const float z=a[p->config.raise_axis]*p->config.raise_sign;
 if(!std::isfinite(g2)||g2>256.f){p->above_count=0;p->raise_armed=false;return;}
 bool shake=p->config.shake_wake&&g2>=3.24f&&g2<=64.f;
 bool raise=false;
 if(p->config.raise_wake){
  if(g2>=.55f&&g2<=1.5f&&z<.2f){p->raise_armed=true;p->above_count=0;}
  else if(p->raise_armed&&g2>=.65f&&g2<=1.5f&&z>=.7f){if(p->above_count<3)++p->above_count;if(p->above_count>=3){raise=true;p->raise_armed=false;p->above_count=0;}}
  else p->above_count=0;
 }
 if((raise||shake)&&now-p->last_wake>=p->config.wake_cooldown_ms){p->last_wake=now;emit(e,c,RioBoardEvent::Wake);}
}
void rio_board_conditioner_release(RioBoardConditioner* p,RioBoardEmit e,void* c){
 if(!p)return;if(p->ptt_active)emit(e,c,RioBoardEvent::Ptt,0);p->ptt_active=false;p->ptt_blocked=true;p->initialized=false;
}
