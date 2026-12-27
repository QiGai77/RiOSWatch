#include "rio_r30_power.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
struct Fake {
 std::array<uint8_t,4> r={0,0xff,0,0xff};
 struct Op {uint8_t reg,value;bool write;};
 std::vector<Op> ops;
 bool stuck=false;
 int fail_at=-1, count=0;
 int forced_pin=-1;
 bool wrong_read=false;
 static bool tx(void* ctx,uint8_t addr,const uint8_t* wr,size_t n,uint8_t* rd,size_t m){
  auto& f=*static_cast<Fake*>(ctx);
  assert(addr==0x49&&wr&&n&&wr[0]<4);
  if(f.stuck||f.count++==f.fail_at)return false;
  uint8_t reg=wr[0];
  if(m){
   assert(n==1&&m==1&&rd);
   f.ops.push_back({reg,0,false});
   uint8_t pins=uint8_t((f.r[1]&~f.r[3])|(f.r[3]&2));
   if(f.forced_pin>=0)pins=uint8_t(f.forced_pin);
   *rd=reg==0?uint8_t(pins^f.r[2]):f.r[reg];
   if(f.wrong_read&&reg==3)*rd^=1;
   return true;
  }
  assert(n==2&&!rd&&reg!=0);
  f.ops.push_back({reg,wr[1],true});
  f.r[reg]=wr[1];
  return true;
 }
 RioR30I2c bus(){return {this,tx};}
};
using S=RioR30PowerState;
int main(){
 {
  Fake f;RioR30Power p(f.bus(),{});
  assert(p.gnss_state()==S::Unknown&&!p.gnss(true)&&!p.amplifier(true));
  assert(p.initialize());
  std::vector<Fake::Op> writes;
  for(auto o:f.ops)if(o.write)writes.push_back(o);
  assert(writes.size()==3&&writes[0].reg==1&&writes[0].value==0xf0&&writes[2].reg==3&&writes[2].value==0xf2);
  assert(p.gnss_state()==S::Disabled&&p.amplifier_state()==S::Disabled);
  auto n=f.ops.size();assert(!p.amplifier(true)&&!p.gnss(true)&&f.ops.size()==n);
 }
 {
  Fake f;RioR30Power p(f.bus(),{true,true});
  assert(p.initialize());
  assert(RioR30Power::gnss_callback(&p,true)&&p.gnss_state()==S::Enabled&&f.r[1]==0xf0&&f.r[3]==0xf0);
  assert(RioR30Power::amp_callback(&p,true)&&p.amplifier_state()==S::Enabled&&f.r[1]==0xf1);
  assert(p.gnss(false)&&p.gnss_state()==S::Disabled&&p.amplifier_state()==S::Enabled);
  assert(p.amplifier(false)&&p.amplifier_state()==S::Disabled);
  std::thread a([&]{for(int i=0;i<100;i++){assert(p.gnss(true));assert(p.gnss(false));}});
  std::thread b([&]{for(int i=0;i<100;i++){assert(p.amplifier(true));assert(p.amplifier(false));}});
  a.join();b.join();assert(p.shutdown()&&p.gnss_state()==S::Disabled&&p.amplifier_state()==S::Disabled);
  for(auto o:f.ops)if(o.write&&o.reg==1)assert(!(o.value&2));
 }
 // Each possible I2C transaction in initialization, including failed reads.
 for(int i=0;i<10;i++){
  Fake f;f.fail_at=i;RioR30Power p(f.bus(),{true,true});
  assert(!p.initialize()&&!p.gnss(true)&&!p.amplifier(true)&&p.gnss_state()==S::Unknown);
 }
 {
  Fake f;RioR30Power p(f.bus(),{true,true});assert(p.initialize()&&p.gnss(true)&&p.amplifier(true));
  f.stuck=true;assert(!p.gnss(false)&&p.gnss_state()==S::Unknown&&p.amplifier_state()==S::Unknown);
  assert(!p.amplifier(false)&&!p.shutdown());f.stuck=false;
  assert(!p.amplifier(true)&&p.gnss_state()==S::Unknown);
  assert(p.initialize()&&p.gnss_state()==S::Disabled&&p.amplifier_state()==S::Disabled);
  f.forced_pin=0;assert(!p.gnss(true)&&p.gnss_state()==S::Unknown);
  f.forced_pin=-1;assert(p.initialize());f.r[3]=0xff;assert(!p.amplifier(true)&&p.amplifier_state()==S::Unknown);
 }
 {
  Fake f;RioR30Power p(f.bus(),{true,true});assert(p.initialize());
  f.wrong_read=true;assert(!p.gnss(true)&&p.gnss_state()==S::Unknown);
 }
 // NACK at every activation/stop stage; subsequent enable must refuse.
 for(int op=0;op<2;op++)for(int i=0;i<9;i++){
  Fake f;RioR30Power p(f.bus(),{true,true});assert(p.initialize());
  if(op)assert(p.amplifier(true));
  f.fail_at=f.count+i;
  assert(!(op?p.amplifier(false):p.gnss(true)));
  assert(p.amplifier_state()==S::Unknown&&!p.gnss(true));
 }
 assert(!RioR30Power::gnss_callback(nullptr,true)&&!RioR30Power::amp_callback(nullptr,true));
 puts("PASS: R30 expander initialization, population gating, GNSS open-drain, amp latch, concurrency, NACK/readback/POR/stuck-stop, explicit recovery");
}
