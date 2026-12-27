#include "rio_ppg.h"
#include <cassert>
#include <deque>
#include <array>
#include <cmath>
#include <cstdio>
struct Fake{
 std::array<uint8_t,256> r{};
 std::deque<uint32_t> fifo;
 uint32_t calls=0,delays=0,starts=0;
 bool nak=false,still=true,reset_stuck=false,read_bad=false;
 Fake(){r[0xff]=0x36;}
 static bool transfer(void* v,uint8_t addr,const uint8_t* w,size_t n,uint8_t* b,size_t m){
  auto& f=*static_cast<Fake*>(v);++f.calls;assert(addr==0x62&&w);
  if(f.nak)return false;
  unsigned reg=w[0];
  if(m){
   assert(n==1&&m<=30&&b);
   if(reg==8){assert(m%3==0&&m/3<=f.fifo.size());if(f.read_bad)return false;
    for(size_t i=0;i<m;i+=3){uint32_t x=f.fifo.front();f.fifo.pop_front();b[i]=x>>16;b[i+1]=x>>8;b[i+2]=x;}return true;}
   for(size_t i=0;i<m;i++){unsigned x=reg+i;b[i]=(x==7)?uint8_t(f.fifo.size()):f.r[x];}
   if(reg==0)f.r[0]=f.r[1]=0;
   return true;
  }
  assert(n==2&&!b);
  if(reg==0x0d&&w[1]==1){
   f.r.fill(0);f.r[0xff]=0x36;f.r[0x0d]=f.reset_stuck?1:0;f.r[0]=1;f.fifo.clear();
  }else if(reg==0x0a&&(w[1]&0x10)){
   f.fifo.clear();f.r[4]=f.r[5]=f.r[6]=f.r[7]=f.r[0xa]=0;
  }else{
   f.r[reg]=w[1];
   if(reg==0x0d&&w[1]==0x0c)++f.starts;
  }
  return true;
 }
 static void delay(void* v,uint32_t ms){assert(ms>=1);static_cast<Fake*>(v)->delays++;}
 static bool motion(void* v,uint32_t){return static_cast<Fake*>(v)->still;}
 RioPpg::Config cfg(bool pop=true){return {{this,transfer,delay},pop,{50000,300000,2,100},motion,this};}
 void pulse(unsigned offset,double hz,size_t n=25){
  for(size_t j=0;j<n;j++){
   auto i=offset+j;double t=i/24.995;
   uint32_t raw=uint32_t(150000+2200*std::sin(6.2831853*hz*t)+180*std::sin(6.2831853*2*hz*t));
   fifo.push_back((1u<<19)|raw);
  }
 }
};
int main(){
 RioAcquiredSensors s{};RioLocalSensors out{};
 {
  Fake f;RioPpg p(f.cfg(false));assert(!p.acquire(0,true,&s)&&!f.calls);
  RioPpg p2(f.cfg());assert(!p2.acquire(0,false,&s)&&f.r[0x0d]==0x0e&&!f.starts);
  unsigned n=f.calls;f.still=false;assert(!p2.acquire(1000,true,&s)&&f.calls==n);
 }
 {
  Fake f;RioPpg p(f.cfg());RioSensorHubConfig hub{};
  hub.ppg_session=RioPpg::hub_session;hub.ppg_session_ctx=&p;
  assert(!rio_sensor_hub_read(hub,0,true,out)&&f.starts==1);
  assert(f.r[0x20]==1&&f.r[0x21]==0&&f.r[0x23]==0x60&&f.r[0x2a]==0&&f.r[0x12]==0&&f.r[0x0d]==0x0c);
  for(unsigned i=0;i<8;i++){f.pulse(i*25,1.2);bool ok=rio_sensor_hub_read(hub,1000*(i+1),true,out);if(i<7)assert(!ok);else assert(ok);}
  assert(out.valid==RIO_SENSOR_HEART&&std::fabs(out.heart_bpm-72)<4&&out.spo2_pct==0);
  assert(!rio_sensor_hub_read(hub,9000,false,out)&&f.r[0x0d]==0x0e&&out.valid==0);
  assert(p.status()==RioPpgStatus::Stopped);
 }
 {
  Fake f;RioPpg p(f.cfg());assert(!p.acquire(0,true,&s));
  for(unsigned i=0;i<8;i++){f.pulse(i*25,1.75);bool ok=p.acquire(1000*(i+1),true,&s);if(i==7)assert(ok&&std::fabs(s.measured.heart_bpm-105)<5);}
  f.still=false;assert(!p.acquire(9000,true,&s)&&!s.measured.valid&&f.r[0x0d]==0x0e);
 }
 for(unsigned test=0;test<7;test++){
  Fake f;RioPpg p(f.cfg());assert(!p.acquire(0,true,&s));f.pulse(0,1.2);
  switch(test){case 0:f.r[6]=1;break;case 1:f.r[0]=1;break;case 2:f.r[0]=8;break;case 3:f.fifo[0]=0x1fu<<19;break;case 4:f.read_bad=true;break;case 5:f.nak=true;break;case 6:f.r[0]=0x20;break;}
  assert(!p.acquire(1000,true,&s)&&!s.measured.valid);
  if(test<6)assert(p.status()==RioPpgStatus::Fault);else assert(p.status()==RioPpgStatus::LowQuality);
  if(test!=5)assert(f.r[0x0d]==0x0e);
 }
 {
  Fake f;RioPpg p(f.cfg());assert(!p.acquire(0,true,&s));
  for(unsigned i=0;i<25;i++)f.fifo.push_back((1u<<19)|100u);
  assert(!p.acquire(1000,true,&s)&&f.r[0x0d]==0x0e&&!s.measured.valid);
  unsigned starts=f.starts;assert(!p.acquire(2000,true,&s)&&f.starts==starts);
 }
 {
  Fake f;RioPpg p(f.cfg());f.r[0xff]=0x12;assert(!p.acquire(0,true,&s)&&f.starts==0&&p.status()==RioPpgStatus::Fault);
 }
 {
  Fake f;RioPpg p(f.cfg());f.reset_stuck=true;assert(!p.acquire(0,true,&s)&&f.starts==0&&p.status()==RioPpgStatus::Fault);
 }
 {
  RioPpgEstimator e;float bpm;uint8_t q;RioPpgCalibration c{50000,300000,2,100};
  for(unsigned i=0;i<e.window;i++)e.push(150000);assert(!e.estimate(c,bpm,q));
  e.clear();uint32_t rng=1;for(unsigned i=0;i<e.window;i++){rng=rng*1664525u+1013904223u;e.push(150000+int(rng%6001u)-3000);}
  assert(!e.estimate(c,bpm,q));
  e.clear();for(unsigned i=0;i<e.window;i++){float hz=i<100?1.2f:2.2f;e.push(uint32_t(150000+2000*std::sin(6.2831853*hz*i/24.995)));}
  assert(!e.estimate(c,bpm,q));
 }
 puts("PASS: PPG FIFO/register mock, synthetic 72/105 BPM, sensor-hub consent/revoke, absent/low-quality/motion/overflow/timeout/reset/tag discard");
}
