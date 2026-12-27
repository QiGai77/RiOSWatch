#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <cassert>
#include <thread>
struct TwoWire{
 uint16_t timeout=40;
 bool partial=false,nack=false,short_rx=false,extra_rx=false,bad_byte=false;
 std::vector<char> events;
 std::vector<uint8_t> tx,rx;
 bool started=false;
 std::thread::id owner;
 uint16_t getTimeOut(){return timeout;}
 void beginTransmission(uint8_t a){assert(a==0x62&&!started);started=true;owner=std::this_thread::get_id();events.push_back('B');tx.clear();}
 void check(){assert(started&&owner==std::this_thread::get_id());}
 size_t write(const uint8_t* p,size_t n){check();if(partial)--n;tx.assign(p,p+n);events.push_back('W');return n;}
 uint8_t endTransmission(bool stop){check();events.push_back(stop?'S':'R');if(stop){started=false;return nack?2:0;}return 0;}
 size_t requestFrom(uint8_t a,size_t n,bool stop){check();assert(a==0x62&&stop&&tx.size()==1&&n<=30);
   started=false;events.push_back('Q');std::this_thread::yield();rx.clear();
   if(nack)return 0;
   if(short_rx)--n;
   if(extra_rx)++n;
   for(size_t i=0;i<n;i++)rx.push_back(uint8_t(i+1));
   return rx.size();
 }
 int available(){return int(rx.size());}
 int read(){if(bad_byte||rx.empty())return -1;int v=rx.front();rx.erase(rx.begin());events.push_back('D');return v;}
 void flush(){tx.clear();rx.clear();events.push_back('F');}
};
