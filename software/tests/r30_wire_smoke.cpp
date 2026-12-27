#include "rio_r30_wire.h"
#include <cassert>
#include <cstdio>
#include <thread>
int main(){
 TwoWire wire;
 FakeSemaphore sem;
 RioR30WireContext c{&wire,&sem,50,50,true};
 auto b=c.backend();
 uint8_t reg=1,out=0,wr[]={1,0xf0};
 auto read=[&]{return b.transfer(b.ctx,0x49,&reg,1,&out,1);};
 auto write=[&]{return b.transfer(b.ctx,0x49,wr,2,nullptr,0);};
 assert(read()&&out==0xff&&(wire.events==std::vector<char>{'B','W','R','Q','D'}));
 wire.events.clear();assert(write()&&wire.reg[1]==0xf0&&(wire.events==std::vector<char>{'B','W','S'}));
 auto n=wire.events.size();assert(!b.transfer(b.ctx,0,&reg,1,&out,1)&&wire.events.size()==n);
 assert(!b.transfer(b.ctx,0x50,&reg,1,&out,1));
 assert(!b.transfer(b.ctx,0x49,nullptr,1,&out,1));
 assert(!b.transfer(b.ctx,0x49,&reg,0,&out,1));
 assert(!b.transfer(b.ctx,0x49,&reg,1,&out,2));
 assert(!b.transfer(b.ctx,0x49,&reg,1,nullptr,1));
 assert(!b.transfer(b.ctx,0x49,wr,2,&out,0));
 wr[0]=0;assert(!write());wr[0]=1;
 c.bus_initialized=false;assert(!read());c.bus_initialized=true;
 c.lock_wait_ticks=portMAX_DELAY;assert(!read());c.lock_wait_ticks=50;
 wire.timeout=0;assert(!read());wire.timeout=51;assert(!write());wire.timeout=40;
 assert(wire.events.size()==n);
 // Actual wrapper uses a single external lock over repeated-start AND drain.
 assert(xSemaphoreTake(&sem,0)==pdTRUE);
 c.lock_wait_ticks=1;std::thread blocked([&]{assert(!read());});blocked.join();
 assert(xSemaphoreGive(&sem)==pdTRUE);c.lock_wait_ticks=50;
 wire.partial_write=true;
 auto old=wire.reg[1];wr[1]=0xf1;assert(!write()&&wire.reg[1]==old);
 wire.partial_write=false;assert(read()); // abort released Wire transaction
 wire.nack=true;out=42;assert(!read()&&out==42&&!write()&&wire.reg[1]==old);
 wire.nack=false;wire.timeout_failure=true;assert(!read()&&out==42&&!write());
 wire.timeout_failure=false;wire.partial_read=true;assert(!read()&&out==42&&wire.available()==0);
 wire.partial_read=false;wire.extra_read=true;assert(!read()&&out==42&&wire.available()==0);
 wire.extra_read=false;wire.negative_read=true;assert(!read()&&out==42&&wire.available()==0);
 wire.negative_read=false;
 assert(read());
 RioR30Power p(c.backend(),{true,true});
 assert(p.initialize()&&p.gnss(false)&&p.amplifier(false));
 std::thread a([&]{for(int i=0;i<60;i++){assert(p.gnss(true));assert(p.gnss(false));}});
 std::thread d([&]{for(int i=0;i<60;i++){
   // Other bus owner obeys exact same mutex, no interleaving.
   assert(xSemaphoreTake(&sem,100)==pdTRUE);
   wire.beginTransmission(0x49);uint8_t r=0;assert(wire.write(&r,1)==1&&wire.endTransmission(false)==0);
   assert(wire.requestFrom(0x49,1,true)==1);assert(wire.read()>=0);
   xSemaphoreGive(&sem);
 }});
 a.join();d.join();assert(p.shutdown());
 puts("PASS: R30 actual TwoWire adapter source + explicit fake SDK, repeated START, shared mutex, length/NACK/timeout/flush rejection, controller integration");
}
