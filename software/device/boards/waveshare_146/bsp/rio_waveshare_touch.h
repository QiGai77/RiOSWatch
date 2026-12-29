#pragma once
#include <cstddef>
#include <cstdint>

namespace rio_ws146 {
// SPD2010 HDP: four-byte header, six-byte point records, or F6 gesture.
// A truncated/unknown report is not evidence of release. Returning Fault
// makes the device port invalidate the current LVGL gesture, not click it.
enum class TouchReport : uint8_t { Fault, Release, Contact, Gesture };
struct TouchSample {TouchReport report=TouchReport::Fault;uint16_t x=0,y=0;};
inline TouchSample decode_touch_report(uint8_t status,const uint8_t* data,size_t len){
 if(!data||len<5||len>64)return {};
 if((status&2)&&data[4]==0xf6)return len>=7?TouchSample{TouchReport::Gesture}:TouchSample{};
 if(!(status&1)||len<10||(len-4)%6)return {};
 TouchSample sample{TouchReport::Release};uint16_t seen=0;
 for(size_t i=4;i+5<len;i+=6){
  const unsigned id=data[i];if(id>10||(seen&(1u<<id)))return {};
  seen|=uint16_t(1u<<id);
  if(data[i+4]&&sample.report==TouchReport::Release){
   sample.report=TouchReport::Contact;
   sample.x=uint16_t(data[i+1]|((data[i+3]&0xf0)<<4));
   sample.y=uint16_t(data[i+2]|((data[i+3]&15)<<8));
  }
 }
 return sample;
}
}
