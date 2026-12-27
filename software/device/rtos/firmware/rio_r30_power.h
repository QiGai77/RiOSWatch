#pragma once
#include <cstddef>
#include <cstdint>
#include <mutex>
#include "rio_board_r33_map.h"

// Verified R30/R33 expander wiring. Never select automatically. Board owner must independently
// verify population locks R30 (GNSS) and R32 (amp) and electrical behavior.
struct RioR30I2c {
 void* ctx=nullptr;
 // One bounded transaction. For reads, repeated START after register pointer.
 // Return false for any incomplete transfer, timeout, bus fault or NACK.
 bool (*transfer)(void*, uint8_t, const uint8_t*, size_t, uint8_t*, size_t)=nullptr;
};
static_assert(rio_r33::amp_expander_pin==0 && rio_r33::gnss_expander_pin==1, "R33 TCA9537 register-mask contract");
enum class RioR30PowerState : uint8_t { Unknown, Disabled, Enabled };
class RioR30Power {
public:
 struct Population { bool gnss_verified=false; bool amp_verified=false; };
 explicit RioR30Power(RioR30I2c bus, Population population)
  :bus_(bus),population_(population){}
 RioR30Power(const RioR30Power&)=delete;
 RioR30Power& operator=(const RioR30Power&)=delete;
 // A reset, start-up or externally detected fault requires explicit re-init.
 // This confirms EXPANDER logic only. An external module/pad/pull may fail.
 bool initialize(){
  std::lock_guard<std::mutex> lock(mu_);
  ready_=false;
  uint8_t ignored;
  if(!read(0,ignored)||!write(1,0xf0)||!expect(1,0x00)
    ||!write(2,0xf0)||!expect(2,0x00)  // clear low-four polarity inversion
    ||!write(3,0xf2)||!verify(0x00,0x02)) return false;
  out_=0; cfg_=2; ready_=true; return true;
 }
 bool gnss(bool on){
  std::lock_guard<std::mutex> lock(mu_);
  if(!ready_||(on&&!population_.gnss_verified)) return false;
  if(!verify(out_,cfg_)) return fault();
  const auto next=uint8_t(on?(cfg_&~2u):(cfg_|2u));
  // P1 latch must always remain 0, never actively drive high.
  if(!write(3,uint8_t(0xf0|next))||!verify(out_,next)) return fault();
  cfg_=next; return true;
 }
 bool amplifier(bool on){
  std::lock_guard<std::mutex> lock(mu_);
  if(!ready_||(on&&!population_.amp_verified)) return false;
  if(!verify(out_,cfg_)) return fault();
  const auto next=uint8_t(on?(out_|1u):(out_&~1u));
  if(!write(1,uint8_t(0xf0|next))||!verify(next,cfg_)) return fault();
  out_=next; return true;
 }
 bool shutdown(){
  std::lock_guard<std::mutex> lock(mu_);
  // May be called after a failure: safe initialization is the only recovery.
  ready_=false;
  if(!write(1,0xf0)||!expect(1,0)
    ||!write(2,0xf0)||!expect(2,0)
    ||!write(3,0xf2)||!verify(0,2)) return false;
  out_=0; cfg_=2; ready_=true; return true;
 }
 RioR30PowerState amplifier_state(){return state(false);}
 RioR30PowerState gnss_state(){return state(true);}
 static bool amp_callback(void* p,bool on){return p&&static_cast<RioR30Power*>(p)->amplifier(on);}
 static bool gnss_callback(void* p,bool on){return p&&static_cast<RioR30Power*>(p)->gnss(on);}
private:
 static constexpr uint8_t address_=rio_r33::io_expander_address;
 RioR30I2c bus_;
 const Population population_;
 std::mutex mu_;
 bool ready_=false;
 uint8_t out_=0,cfg_=2;
 bool read(uint8_t reg,uint8_t& value){
  return bus_.transfer&&bus_.transfer(bus_.ctx,address_,&reg,1,&value,1);
 }
 bool write(uint8_t reg,uint8_t value){
  const uint8_t bytes[]={reg,value};
  return bus_.transfer&&bus_.transfer(bus_.ctx,address_,bytes,2,nullptr,0);
 }
 bool expect(uint8_t reg,uint8_t low){
  uint8_t actual=0;return read(reg,actual)&&(actual&0x0f)==low;
 }
 bool verify(uint8_t out,uint8_t cfg){
  // Input register reflects pin logic (non-inverted). P1 inputs pulled high.
  // P2/P3 output low. Ignore reserved upper bits.
  return !(out&0x0e)&&!(cfg&0x0d)&&expect(1,out)&&expect(2,0)
    &&expect(3,cfg)&&expect(0,uint8_t(out|(cfg&2)));
 }
 bool fault(){
  ready_=false;
  // Best effort writes ONLY in safe order; no assertion of success.
  // Do not attempt direction change if latch cannot be confirmed low.
  if(write(1,0xf0)&&expect(1,0))write(3,0xf2);
  return false;
 }
 RioR30PowerState state(bool gnss){
  std::lock_guard<std::mutex> lock(mu_);
  if(!ready_||!verify(out_,cfg_)){if(ready_)fault();return RioR30PowerState::Unknown;}
  return (gnss?!(cfg_&2):(out_&1))?RioR30PowerState::Enabled:RioR30PowerState::Disabled;
 }
};
