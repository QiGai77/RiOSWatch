#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstring>

// Pure bounded BLE framing. A malformed fragment invalidates the entire message.
namespace rio_connect {
constexpr size_t MaxMessage=2048, MaxFrame=256;
enum class FrameResult { Partial, Complete, Invalid };
struct Reassembly {
 char body[MaxMessage+1]{};
 size_t length=0;
 uint16_t index=0;
 uint32_t started=0;
 bool active=false;
 void reset(){length=0;index=0;active=false;body[0]=0;}
 void expire(uint32_t now){if(active&&uint32_t(now-started)>=5000)reset();}
 FrameResult accept(const uint8_t* p,size_t n,uint32_t now){
  expire(now);
  if(!p||n<5||n>MaxFrame||p[0]!=1||(p[1]&~3)||!(n-4)){reset();return FrameResult::Invalid;}
  const unsigned i=(unsigned(p[2])<<8)|p[3];const bool start=p[1]&1,end=p[1]&2;
  if(start){if(active||i){reset();return FrameResult::Invalid;}reset();active=true;started=now;}
  if(!active||i!=index||length+n-4>MaxMessage){reset();return FrameResult::Invalid;}
  // NUL may never occur literally in a JSON text.
  if(memchr(p+4,0,n-4)){reset();return FrameResult::Invalid;}
  memcpy(body+length,p+4,n-4);length+=n-4;body[length]=0;++index;
  if(end){active=false;return FrameResult::Complete;}
  return FrameResult::Partial;
 }
};
inline bool id_valid(const char* p){
 if(!p||strlen(p)!=32)return false;
 for(unsigned i=0;i<32;++i)if(!((p[i]>='0'&&p[i]<='9')||(p[i]>='a'&&p[i]<='f')))return false;
 return true;
}
inline bool text_valid(const char* p,size_t max,bool nonempty=true){
 if(!p)return false;size_t n=strlen(p);if(n>max||(nonempty&&!n))return false;
 for(size_t i=0;i<n;){
  const uint8_t b=p[i++];if(b<0x80){if(b<0x20||b==0x7f)return false;continue;}
  unsigned count=0;uint32_t cp=0,min=0;
  if(b>=0xc2&&b<=0xdf){count=1;cp=b&31;min=0x80;}
  else if(b>=0xe0&&b<=0xef){count=2;cp=b&15;min=0x800;}
  else if(b>=0xf0&&b<=0xf4){count=3;cp=b&7;min=0x10000;}
  else return false;
  if(i+count>n)return false;
  while(count--){uint8_t c=p[i++];if((c&0xc0)!=0x80)return false;cp=(cp<<6)|(c&63);}
  if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
 }
 return true;
}
}
