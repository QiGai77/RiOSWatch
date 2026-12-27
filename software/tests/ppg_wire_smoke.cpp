#include "rio_ppg_wire.h"
#include <cassert>
#include <cstdio>
#include <thread>
int main(){
 TwoWire w;FakeSemaphore sem;
 RioR30WireContext shared{&w,&sem,20,50,true};RioPpgWireContext adapter{&shared};
 auto b=adapter.backend();
 uint8_t reg=8,buf[30]{};
 auto read=[&]{return b.transfer(b.ctx,0x62,&reg,1,buf,sizeof buf);};
 assert(read()&&buf[0]==1&&buf[29]==30&&w.available()==0);
 assert(w.events[0]=='B'&&w.events[1]=='W'&&w.events[2]=='R'&&w.events[3]=='Q'&&w.events[4]=='D');
 auto saved=w.events.size();assert(!b.transfer(b.ctx,0x49,&reg,1,buf,1)&&!b.transfer(b.ctx,0,&reg,1,buf,1)&&w.events.size()==saved);
 w.timeout=51;assert(!read());w.timeout=40;
 assert(xSemaphoreTake(&sem,0)==pdTRUE);shared.lock_wait_ticks=1;std::thread t([&]{assert(!read());});t.join();xSemaphoreGive(&sem);shared.lock_wait_ticks=20;
 uint8_t tx[]={0x0d,0x0e};auto write=[&]{return b.transfer(b.ctx,0x62,tx,2,nullptr,0);};
 assert(write());
 w.partial=true;assert(!write());w.partial=false;assert(w.tx.empty());
 buf[0]=77;w.nack=true;assert(!write()&&!read()&&buf[0]==77);w.nack=false;
 w.short_rx=true;assert(!read()&&buf[0]==77&&w.available()==0);w.short_rx=false;
 w.extra_rx=true;assert(!read()&&buf[0]==77&&w.available()==0);w.extra_rx=false;
 w.bad_byte=true;assert(!read()&&buf[0]==77&&w.available()==0);w.bad_byte=false;
 assert(read());
 puts("PASS: PPG Wire shared lock, repeated START, 30-byte burst, strict addr, timeout/NACK/short/partial atomic buffer");
}
