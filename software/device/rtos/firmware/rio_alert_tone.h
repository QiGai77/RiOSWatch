#pragma once
#include "rio_local_music.h"
// A bounded alert tone sharing the existing worker-owned speaker. No second
// DMA owner, no external assets, no vibration claim on Waveshare LCD 1.46.
struct RioAlertTone {
 static constexpr unsigned rate=24000, chunk=480;
 bool active=false;
 unsigned phase=0;
 void stop(const RioAudioOutput& out){
  if(active)out.end(out.ctx,true);
  active=false;phase=0;
 }
 bool poll(bool request,const RioAudioOutput& out){
  if(!request){stop(out);return true;}
  if(!out.begin||!out.write||!out.end)return false;
  if(!active){
   if(!out.begin(out.ctx,rate,rate))return false;
   active=true;phase=0;
  }
  int16_t block[chunk]{};
  // Two short pips per second. Triangle wave and short onset/release ramps.
  for(unsigned i=0;i<chunk;i++){
   unsigned t=(phase+i)%rate, local=t<4320?t:t>=7200&&t<11520?t-7200:4320;
   if(local>=4320)continue;
   int p=int((local*880u)%rate);
   int wave=(p<12000?p:24000-p)-6000;
   unsigned env=local<120?local:4320-local<120?4320-local:120;
   block[i]=int16_t(wave*int(env)*3/720); // <= 3000 counts, separate software volume
  }
  if(!out.write(out.ctx,block,chunk)){stop(out);return false;}
  phase=(phase+chunk)%rate;return true;
 }
};
