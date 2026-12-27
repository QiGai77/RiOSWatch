#include "rio_ppg_wire.h"
#include <Arduino.h>
#include <cstring>
namespace {struct Held {SemaphoreHandle_t h;~Held(){xSemaphoreGive(h);}};}
void RioPpgWireContext::delay_ms(void*,uint32_t ms){delay(ms);}
bool RioPpgWireContext::transfer(void* ctx,uint8_t addr,const uint8_t* tx,size_t n,uint8_t* rx,size_t m){
 auto* self=static_cast<RioPpgWireContext*>(ctx);auto* c=self?self->shared:nullptr;
 if(!c||!c->wire||!c->bus_mutex||!c->bus_initialized||!tx||addr!=rio_r33::ppg_address||
    c->lock_wait_ticks==portMAX_DELAY||!c->max_transaction_ms||c->max_transaction_ms>1000)return false;
 bool read=n==1&&rx&&m&&m<=30;
 bool write=n==2&&!rx&&!m;
 if(!read&&!write)return false;
 if(xSemaphoreTake(c->bus_mutex,c->lock_wait_ticks)!=pdTRUE)return false;
 Held held{c->bus_mutex};auto& w=*c->wire;
 uint16_t timeout=w.getTimeOut();if(!timeout||timeout>c->max_transaction_ms)return false;
 w.beginTransmission(addr);
 if(w.write(tx,n)!=n){w.flush();(void)w.endTransmission(true);return false;}
 if(write)return w.endTransmission(true)==0;
 if(w.endTransmission(false)!=0){w.flush();return false;}
 if(w.requestFrom(addr,m,true)!=m||w.available()!=int(m)){w.flush();return false;}
 uint8_t result[30]{};
 for(size_t i=0;i<m;i++){int v=w.read();if(v<0||v>255){w.flush();return false;}result[i]=uint8_t(v);}
 if(w.available()!=0){w.flush();return false;}
 std::memcpy(rx,result,m);return true;
}
