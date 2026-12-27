#include "rio_r30_wire.h"
namespace {
struct HeldMutex {
 SemaphoreHandle_t handle;
 ~HeldMutex(){xSemaphoreGive(handle);}
};
}
bool RioR30WireContext::transfer(void* p,uint8_t address,const uint8_t* tx,size_t txlen,uint8_t* rx,size_t rxlen){
 const auto* c=static_cast<RioR30WireContext*>(p);
 // Exactly one TCA9537 register transaction; reject general call, writes
 // to read-only input register, malformed buffers and arbitrary devices.
 if(!c||!c->wire||!c->bus_mutex||!c->bus_initialized||!tx||
    address!=rio_r33::io_expander_address||c->lock_wait_ticks==portMAX_DELAY||
    !c->max_transaction_ms||c->max_transaction_ms>1000)return false;
 const bool read=txlen==1&&rx&&rxlen==1&&tx[0]<=3;
 const bool write=txlen==2&&!rx&&!rxlen&&tx[0]>=1&&tx[0]<=3;
 if(!read&&!write)return false;
 if(xSemaphoreTake(c->bus_mutex,c->lock_wait_ticks)!=pdTRUE)return false;
 HeldMutex held{c->bus_mutex};
 auto& wire=*c->wire;
 const uint16_t timeout=wire.getTimeOut();
 if(!timeout||timeout>c->max_transaction_ms)return false;
 wire.beginTransmission(address);
 if(wire.write(tx,txlen)!=txlen){
  // Arduino 3.3.11 flush clears buffered TX/RX bytes. Complete a STOP
  // to release Wire's internal lock without sending partial register data.
  wire.flush();
  (void)wire.endTransmission(true);
  return false;
 }
 if(write)return wire.endTransmission(true)==0;
 // In ESP32 Wire 3.3.11, endTransmission(false) defers the combined
 // transfer to requestFrom; no other client may intervene until drained.
 if(wire.endTransmission(false)!=0){wire.flush();return false;}
 const size_t count=wire.requestFrom(address,size_t(1),true);
 if(count!=1||wire.available()!=1){wire.flush();return false;}
 const int value=wire.read();
 if(value<0||value>255||wire.available()!=0){wire.flush();return false;}
 // Only commit the caller's byte after full transfer and validation.
 rx[0]=static_cast<uint8_t>(value);
 return true;
}
