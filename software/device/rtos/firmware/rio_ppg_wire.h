#pragma once
#include "rio_ppg.h"
#include "rio_r30_wire.h"
// Share exactly the same owner-managed bus context and mutex as TCA9537.
// It does NOT broaden the address whitelist of RioR30WireContext.
struct RioPpgWireContext{
 RioR30WireContext* shared=nullptr;
 RioPpgBus backend(){return {this,transfer,delay_ms};}
 static bool transfer(void*,uint8_t,const uint8_t*,size_t,uint8_t*,size_t);
 static void delay_ms(void*,uint32_t);
};
