#pragma once
#include "rio_sensor_hub.h"
#include <array>
#include <cstddef>
#include <cstdint>

// MAXM86161A, R29 rear daughterboard, fixed 7-bit address 0x62.
// Single sensor-worker ownership. No default population/calibration.
struct RioPpgBus {
 void* ctx=nullptr;
 bool (*transfer)(void*,uint8_t,const uint8_t*,size_t,uint8_t*,size_t)=nullptr;
 void (*delay_ms)(void*,uint32_t)=nullptr;
};
struct RioPpgCalibration {
 uint32_t dc_min=0,dc_max=0; // actual optical-stack, skin/contact qualification
 uint16_t modulation_min_permille=0,modulation_max_permille=0;
};
enum class RioPpgStatus:uint8_t {Unavailable,Stopped,Collecting,LowQuality,Valid,Fault};
class RioPpgEstimator {
public:
 static constexpr unsigned window=200;
 void clear(){used_=head_=0;}
 void push(uint32_t raw){samples_[head_]=raw;head_=(head_+1)%window;if(used_<window)++used_;}
 bool estimate(const RioPpgCalibration&,float& bpm,uint8_t& quality) const;
 static bool calibration_ok(const RioPpgCalibration&);
private:
 std::array<uint32_t,window> samples_{};
 unsigned used_=0,head_=0;
 uint32_t at(unsigned i) const{return samples_[(head_+i)%window];}
};
class RioPpg {
public:
 struct Config {
  RioPpgBus bus;
  bool population_verified=false;
  RioPpgCalibration calibration{};
  // Must verify fresh independent IMU stillness; never a default true stub.
  bool (*motion_ok)(void*,uint32_t)=nullptr;
  void* motion_ctx=nullptr;
 };
 explicit RioPpg(const Config& cfg):cfg_(cfg){}
 // Called with consent + board-specific physical/power qualification via Config.
 // No network, no persistence, no Spo2.
 bool acquire(uint32_t now,bool allowed,RioAcquiredSensors*);
 bool stop(); // true only when known IC confirmed SHDN (not boost rail)
 RioPpgStatus status()const{return status_;}
 static bool hub_session(void*,uint32_t,bool,RioAcquiredSensors*);
private:
 const Config cfg_;
 RioPpgEstimator estimator_;
 RioPpgStatus status_=RioPpgStatus::Unavailable;
 bool identified_=false,running_=false,fault_=false;
 uint32_t last_poll_=0,backoff_started_=0;
 bool backing_off_=false;
 bool read(uint8_t,uint8_t*,size_t);
 bool write(uint8_t,uint8_t);
 bool set(uint8_t,uint8_t,uint8_t mask=0xff);
 bool begin(uint32_t);
 bool fault();
 bool flush();
};
