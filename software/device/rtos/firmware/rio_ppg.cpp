#include "rio_ppg.h"
#include "rio_board_r33_map.h"
#include <algorithm>
#include <cmath>

bool RioPpgEstimator::calibration_ok(const RioPpgCalibration& c){
 return c.dc_min>=100&&c.dc_min<c.dc_max&&c.dc_max<=510000&&
   c.modulation_min_permille>=1&&c.modulation_min_permille<c.modulation_max_permille&&c.modulation_max_permille<=300;
}
bool RioPpgEstimator::estimate(const RioPpgCalibration& c,float& bpm,uint8_t& quality)const{
 bpm=0;quality=0;
 if(used_!=window||!calibration_ok(c))return false;
 // 25sps, 8s contiguous window. Reject clipping/no-contact and large DC
 // excursions before frequency estimator. Limits are engineering heuristics.
 double sum=0;uint32_t lo=524287,hi=0;
 for(unsigned i=0;i<window;i++){
  auto x=at(i);if(x<c.dc_min||x>c.dc_max)return false;
  sum+=x;lo=std::min(lo,x);hi=std::max(hi,x);
 }
 const float dc=float(sum/window);
 if(float(hi-lo)*1000.f/dc>c.modulation_max_permille)return false;
 constexpr unsigned half=12,n=window-2*half;
 std::array<float,n> signal{};
 uint64_t rolling=0;
 for(unsigned i=0;i<=2*half;i++)rolling+=at(i);
 double sum2=0,avg=0;
 for(unsigned i=0;i<n;i++){
  // Centered 25-sample moving average for DC removal; 3-tap smoothing.
  const float y=(float(at(i+half-1))+2.f*float(at(i+half))+float(at(i+half+1)))*.25f-float(rolling)/25.f;
  signal[i]=y;avg+=y;
  if(i+1<n)rolling=rolling-at(i)+at(i+2*half+1);
 }
 avg/=n;
 for(auto& x:signal){x-=float(avg);sum2+=double(x)*x;}
 const float rms=float(std::sqrt(sum2/n));
 const float modulation=2000.f*rms/dc;
 if(modulation<c.modulation_min_permille||modulation>c.modulation_max_permille)return false;
 // Correlation over physically plausible 40--180 bpm; identify first strong
 // local maximum, reject ambiguous/noisy/truncated windows.
 constexpr unsigned minlag=8,maxlag=38;
 std::array<float,maxlag+2> cor{};
 float best=-1;
 for(unsigned lag=minlag-1;lag<=maxlag+1;lag++){
  double xy=0,xx=0,yy=0;
  for(unsigned i=0;i+lag<n;i++){float x=signal[i],y=signal[i+lag];xy+=double(x)*y;xx+=double(x)*x;yy+=double(y)*y;}
  cor[lag]=(xx>0&&yy>0)?float(xy/std::sqrt(xx*yy)):0;
  if(lag>=minlag&&lag<=maxlag)best=std::max(best,cor[lag]);
 }
 unsigned chosen=0;
 for(unsigned lag=minlag;lag<=maxlag;lag++){
  if(cor[lag]>=0.82f&&cor[lag]>=best-.10f&&cor[lag]>=cor[lag-1]&&cor[lag]>=cor[lag+1]){chosen=lag;break;}
 }
 if(!chosen)return false;
 // Independently validate repeated threshold crossings and regular intervals.
 // Correlation alone can accept isolated bursts or repetitive artifacts.
 unsigned last=0,crossings=0;float period_sum=0;
 const float threshold=rms*.35f;
 for(unsigned i=1;i<n;i++)if(signal[i-1]<=threshold&&signal[i]>threshold){
  if(crossings){unsigned d=i-last;
   if(d<minlag||d>maxlag||std::fabs(float(d)-float(chosen))>std::max(2.f,.16f*chosen))return false;
   period_sum+=d;
  }
  last=i;++crossings;
 }
 if(crossings<4)return false;
 float mean_period=period_sum/float(crossings-1);
 bpm=60.f*24.995f/mean_period;
 if(!std::isfinite(bpm)||bpm<40||bpm>180){bpm=0;return false;}
 // This is a repeatability score, NOT probability of accuracy or clinical confidence.
 quality=uint8_t(std::clamp(int(cor[chosen]*100.f),82,100));
 return true;
}

bool RioPpg::read(uint8_t reg,uint8_t* out,size_t n){
 return cfg_.bus.transfer&&cfg_.bus.transfer(cfg_.bus.ctx,rio_r33::ppg_address,&reg,1,out,n);
}
bool RioPpg::write(uint8_t reg,uint8_t value){
 const uint8_t bytes[]{reg,value};
 return cfg_.bus.transfer&&cfg_.bus.transfer(cfg_.bus.ctx,rio_r33::ppg_address,bytes,2,nullptr,0);
}
bool RioPpg::set(uint8_t reg,uint8_t value,uint8_t mask){
 uint8_t v=0;return write(reg,value)&&read(reg,&v,1)&&(v&mask)==(value&mask);
}
bool RioPpg::flush(){
 uint8_t ptrs[4]{},conf=0;
 return write(0x0a,0x10)&&read(0x0a,&conf,1)&&!(conf&0x1e)&&read(0x04,ptrs,4)
    &&!(ptrs[0]&0x7f)&&!(ptrs[1]&0x7f)&&!(ptrs[2]&0x7f)&&ptrs[3]==0;
}
bool RioPpg::stop(){
 estimator_.clear();running_=false;
 if(!identified_){
  if(!cfg_.population_verified||!cfg_.bus.transfer){status_=RioPpgStatus::Unavailable;return false;}
  uint8_t id=0;
  if(!read(0xff,&id,1)||id!=0x36){fault_=true;status_=RioPpgStatus::Fault;return false;}
  identified_=true;
 }
 if(!set(0x0d,0x0e,0x0f)){fault_=true;status_=RioPpgStatus::Fault;return false;}
 status_=fault_?RioPpgStatus::Fault:RioPpgStatus::Stopped;return true;
}
bool RioPpg::fault(){
 fault_=true;
 // Best effort shutdown, and never report a measurement / auto-restart.
 (void)stop();status_=RioPpgStatus::Fault;return false;
}
bool RioPpg::begin(uint32_t now){
 uint8_t id=0,sys=0,ignored[2]{};
 if(!read(0xff,&id,1)||id!=0x36){fault_=true;status_=RioPpgStatus::Fault;return false;}
 identified_=true;
 if(!write(0x0d,0x01))return fault();
 cfg_.bus.delay_ms(cfg_.bus.ctx,2);
 if(!read(0x0d,&sys,1)||(sys&1)||!set(0x0d,0x0e,0x0f)||
    !read(0x00,ignored,2))return fault();
 // A datasheet rev1: 0x11 ADC range code2 31.25uA / 117.3us integration,
 // LED settling 12us, 25sps, one green sequence, 31mA driver range.
 // 0x60 PA about 11.7mA nominal. Never increment current automatically.
 const uint8_t config[][2]={{0x02,0x28},{0x03,0},{0x09,0x40},{0x0a,0},
  {0x10,0},{0x11,0x0b},{0x12,0},{0x13,0xc0},{0x15,1},{0x16,0},
  {0x20,1},{0x21,0},{0x22,0},{0x2a,0},{0x23,0x60},{0x24,0},{0x25,0},{0x29,0}};
 for(auto& reg:config)if(!set(reg[0],reg[1]))return fault();
 if(!flush()||!read(0,ignored,2)||!set(0x0d,0x0c,0x0f))return fault();
 estimator_.clear();last_poll_=now;running_=true;status_=RioPpgStatus::Collecting;return true;
}
bool RioPpg::acquire(uint32_t now,bool allowed,RioAcquiredSensors* out){
 if(!out)return false;
 *out={};
 // Always refuse unreadable/unqualified hardware. Explicit motion gate and
 // optical calibration required, even with owner permission.
 if(!cfg_.population_verified||!cfg_.bus.transfer)return false;
 if(!allowed||!cfg_.bus.delay_ms||!cfg_.motion_ok||
    !RioPpgEstimator::calibration_ok(cfg_.calibration)||!cfg_.motion_ok(cfg_.motion_ctx,now)){
  // If verified hardware is installed, MCU software reset may not have reset
  // the AFE; explicitly quiesce at first invocation, even without consent.
  if(running_||(!identified_&&!fault_))(void)stop();
  return false;
 }
 if(fault_)return false;
 if(backing_off_){if(now-backoff_started_<10000)return false;backing_off_=false;}
 if(!running_){(void)begin(now);return false;}
 uint32_t elapsed=now-last_poll_;
 if(elapsed<100)return false; // avoid unnecessary I2C
 last_poll_=now;
 uint8_t status[2]{},counts[2]{};
 if(elapsed>1500||!read(0,status,2)||!read(6,counts,2))return fault();
 if(status[0]&0x09)return fault(); // power-reset or LED noncompliance
 if(counts[0]&0x7f||counts[1]>=128)return fault(); // samples lost
 // Ambient overflow or sequence gap invalidates the complete acquisition.
 unsigned expected=(elapsed+20)/40;
 unsigned count=counts[1];
 if((status[0]&0x20)||count+3<expected||count>expected+3||count>40){
  if(!stop())return fault();
  status_=RioPpgStatus::LowQuality;backing_off_=true;backoff_started_=now;return false;
 }
 if(!count){estimator_.clear();status_=RioPpgStatus::Collecting;return false;}
 // Read a complete 3-byte tagged sample burst (max 30 bytes; default Wire
 // buffer fits) and consume up to 40 items per worker call (~1.2 KB/s bus peak).
 while(count){
  unsigned items=std::min(10u,count);uint8_t data[30]{};
  if(!read(8,data,items*3))return fault();
  for(unsigned i=0;i<items;i++){
   auto* b=data+3*i;uint32_t raw=(uint32_t(b[0])<<16)|(uint32_t(b[1])<<8)|b[2];
   if((raw>>19)!=1)return fault(); // incorrect FIFO alignment/tag
   uint32_t value=raw&0x7ffff;
   if(value<cfg_.calibration.dc_min||value>cfg_.calibration.dc_max){
    if(!stop())return fault();
    status_=RioPpgStatus::LowQuality;backing_off_=true;backoff_started_=now;return false;
   }
   estimator_.push(value);
  }
  count-=items;
 }
 float bpm=0;uint8_t quality=0;
 if(!estimator_.estimate(cfg_.calibration,bpm,quality)){status_=RioPpgStatus::LowQuality;return false;}
 status_=RioPpgStatus::Valid;out->captured_ms=now;out->quality_pct=quality;
 out->measured.valid=RIO_SENSOR_HEART;out->measured.heart_bpm=bpm;return true;
}
bool RioPpg::hub_session(void* p,uint32_t now,bool allowed,RioAcquiredSensors* out){
 return p&&static_cast<RioPpg*>(p)->acquire(now,allowed,out);
}
