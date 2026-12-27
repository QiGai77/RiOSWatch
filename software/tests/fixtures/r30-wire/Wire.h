#pragma once
#include <cstdint>
#include <cstddef>
#include <cassert>
#include <vector>
#include <thread>
#include <array>
class TwoWire {
public:
 std::array<uint8_t,4> reg{0,0xff,0,0xff};
 std::vector<char> events;
 bool partial_write=false,nack=false,timeout_failure=false,partial_read=false,extra_read=false,negative_read=false;
 uint16_t timeout=40;
 uint16_t getTimeOut(){return timeout;}
 void beginTransmission(uint8_t a){assert(a==0x49&&!started);started=true;owner=std::this_thread::get_id();tx.clear();events.push_back('B');}
 size_t write(const uint8_t* d,size_t n){check();size_t k=partial_write?n-1:n;tx.assign(d,d+k);events.push_back('W');return k;}
 uint8_t endTransmission(bool stop){check();events.push_back(stop?'S':'R');if(stop){
   if(!nack&&!timeout_failure&&tx.size()==2)reg[tx[0]]=tx[1];
   started=false;return nack?2:timeout_failure?5:0;}
   assert(tx.size()==1);return 0;
 }
 size_t requestFrom(uint8_t a,size_t n,bool stop){check();assert(a==0x49&&n==1&&stop&&tx.size()==1);events.push_back('Q');
   std::this_thread::yield();
   started=false;rx.clear();
   if(!nack&&!timeout_failure&&!partial_read){uint8_t r=tx[0];rx.push_back(r==0?uint8_t(((reg[1]&~reg[3])|(reg[3]&2))^reg[2]):reg[r]);}
   if(extra_read){rx.push_back(99);}
   return rx.size();
 }
 int available(){return static_cast<int>(rx.size());}
 int read(){if(negative_read||rx.empty())return -1;int x=rx.front();rx.erase(rx.begin());events.push_back('D');return x;}
 void flush(){events.push_back('F');tx.clear();rx.clear();}
private:
 bool started=false;
 std::thread::id owner;
 std::vector<uint8_t> tx,rx;
 void check(){assert(started&&owner==std::this_thread::get_id());}
};
