#pragma once
#include <math.h>
#include <stdint.h>
// Pure procedural, testable motion. Time is seconds within the current state.
// No media audio, control, network or task execution occurs here.
enum SeedMode : uint8_t {
  SEED_IDLE, SEED_LISTEN, SEED_THINK, SEED_SEARCH, SEED_CODE, SEED_FILES,
  SEED_PC, SEED_PHONE, SEED_REMINDER, SEED_SPEAK, SEED_MUSIC, SEED_DONE, SEED_APPROVAL
};
struct SeedPose { float x=0,y=0,sx=1,sy=1,gx=0,gy=0,open=1,tilt=0; };
static inline float seed_clamp(float x,float a,float b){return fminf(b,fmaxf(a,x));}
static inline float seed_smooth(float x){x=seed_clamp(x,0,1);return x*x*(3-2*x);}
static inline SeedPose seed_pose(SeedMode mode,float t,float level=0) {
  constexpr float kPi=3.14159265358979f;
  t=fmaxf(t,0);level=seed_clamp(level,0,1);
  SeedPose p;float squish=0,base=1,blinkPeriod=5.2f;
  switch(mode){
    case SEED_IDLE:
      p.y=-1.8f*sinf(t*1.9f);squish=.018f*sinf(t*1.9f);
      p.gx=1.8f*sinf(t*.85f);blinkPeriod=5.2f;break;
    case SEED_LISTEN:
      p.y=-3.5f*sinf(t*2.6f);squish=.025f*sinf(t*2.6f);
      base=1+.018f*level;p.open=1.07f;p.gx=2*sinf(t*1.4f);p.gy=-4;break;
    case SEED_THINK:
      p.y=-5.5f*sinf(t*2.7f);p.x=2.5f*sinf(t*1.6f);
      squish=.044f*sinf(t*2.7f);p.gx=6*sinf(t*1.4f);p.gy=-5-2*sinf(t*1.4f);p.open=.87f;p.tilt=2.1f*sinf(t*1.4f);break;
    case SEED_SEARCH:
      p.x=6.5f*sinf(t*2);p.y=-5*sinf(t*2.9f);squish=.045f*sinf(t*2.9f);
      p.gx=9*sinf(t*2);p.gy=-3+3*sinf(t*1.15f);p.open=1.10f;p.tilt=1.8f*sinf(t*2);blinkPeriod=4.8f;break;
    case SEED_CODE:
      p.y=-2.7f*sinf(t*5.4f);p.x=1.7f*sinf(t*3);
      squish=.035f*sinf(t*5.4f);p.gx=8*sinf(t*4.2f);p.gy=1.5f+2*sinf(t*2.1f);p.open=.68f;p.tilt=1.2f*sinf(t*3.3f);blinkPeriod=4.2f;break;
    case SEED_FILES:
      p.x=4*sinf(t*3.5f);p.y=-5.7f*fabsf(sinf(t*3.5f));
      squish=.06f*sinf(t*7);p.gx=5*sinf(t*3.5f);p.gy=2+2*sinf(t*2.1f);p.open=.93f;break;
    case SEED_PC:
      p.x=3.9f*sinf(t*2.3f);p.y=-4.5f*sinf(t*4.4f);squish=.046f*sinf(t*4.4f);
      p.gx=8*sinf(t*2.3f);p.gy=2.5f*sinf(t*1.5f);p.open=1.02f;p.tilt=1.8f*sinf(t*2.3f);break;
    case SEED_PHONE:
      p.x=5.5f+3.5f*sinf(t*1.8f);p.y=3.5f+2.2f*sinf(t*4.5f);
      squish=-.035f+.026f*sinf(t*4.5f);p.gx=3.7f*sinf(t*3.7f);p.gy=10+2.5f*sinf(t*3.7f);p.open=.86f;p.tilt=2.6f;break;
    case SEED_REMINDER:
      p.y=-5*fabsf(sinf(t*3.2f));squish=.045f*sinf(t*6.4f);
      p.gx=2*sinf(t*3.2f);p.gy=-3;p.open=1.02f;break;
    case SEED_SPEAK:
      p.y=-2.5f*sinf(t*4.4f);squish=.026f*sinf(t*4.4f)+.035f*level;
      base=.98f+.025f*level;p.gx=2.1f*sinf(t*2);p.open=.91f+.13f*level;break;
    case SEED_MUSIC:
      p.x=8.5f*sinf(t*2.8f);p.y=-4.2f*sinf(t*5.6f);
      squish=.052f*sinf(t*5.6f);p.gx=2.8f*sinf(t*2.8f);p.gy=-2;p.tilt=2.8f*sinf(t*2.8f);
      p.open=.55f+.37f*sinf(t*2.8f);blinkPeriod=4.2f;break;
    case SEED_DONE: {
      const float envelope=1-seed_smooth(t/2.5f);
      const float wave=sinf(t*6.3f);
      p.y=-11*fabsf(wave)*envelope;squish=.095f*sinf(t*12.6f)*envelope;
      p.x=3*sinf(t*6.3f)*envelope;p.gy=-3*envelope;
      p.open=1-.65f*fabsf(wave)*envelope;p.tilt=1.6f*wave*envelope;break;}
    case SEED_APPROVAL:
      p.y=-1.5f*sinf(t*1.9f);squish=.016f*sinf(t*1.9f);p.gy=-3;p.open=1.07f;break;
  }
  const float bp=fmodf(t+1.7f,blinkPeriod);
  if(bp<.18f)p.open*=1-.94f*sinf(kPi*bp/.18f);
  p.open=seed_clamp(p.open,.06f,1.15f);
  p.sx=base*(1-squish);p.sy=base*(1+squish);return p;
}
static inline SeedPose seed_lerp(const SeedPose&a,const SeedPose&b,float t) {
  t=seed_smooth(t);SeedPose p;
  p.x=a.x+(b.x-a.x)*t;p.y=a.y+(b.y-a.y)*t;p.sx=a.sx+(b.sx-a.sx)*t;p.sy=a.sy+(b.sy-a.sy)*t;
  p.gx=a.gx+(b.gx-a.gx)*t;p.gy=a.gy+(b.gy-a.gy)*t;p.open=a.open+(b.open-a.open)*t;p.tilt=a.tilt+(b.tilt-a.tilt)*t;return p;
}
