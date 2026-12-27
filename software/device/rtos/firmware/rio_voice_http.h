#pragma once
// Minimal bounded HTTP/1.x response reader for the fixed RiOS voice endpoints.
// Transport callbacks run only in the voice worker. Never stop TLS from the UI task.
#include "rio_voice.h"
#include <cstdint>
#include <cstring>
#include <cctype>
namespace rio_voice_http {
inline bool equals_ascii(const char* a,const char* b){
 while(*a&&*b){if(std::tolower((unsigned char)*a++)!=std::tolower((unsigned char)*b++))return false;}
 return *a==*b;
}
inline bool number(const char* s,uint32_t& n){
 if(!*s)return false;
 uint64_t v=0;
 for(;*s;s++){if(*s<'0'||*s>'9')return false;v=v*10+unsigned(*s-'0');if(v>UINT32_MAX)return false;}
 n=uint32_t(v);return true;
}
template<size_t N> inline bool field(char(&dst)[N],const char* s){size_t n=std::strlen(s);if(!n||n>=N)return false;std::memcpy(dst,s,n+1);return true;}
class Header {
 RioVoiceHttpResponse& out;bool tts;
 char line[512]{};size_t used=0,total=0;bool cr=false,status_line=true;unsigned seen=0;
 enum Bits{Length=1,Type=2,Hash=4,Rate=8,Channels=16,BitsPerSample=32};
 bool once(unsigned bit){if(seen&bit)return false;seen|=bit;return true;}
 bool consume(){
  line[used]=0;
  if(status_line){status_line=false;if(used<12||((std::strncmp(line,"HTTP/1.0 ",9)&&std::strncmp(line,"HTTP/1.1 ",9)))||std::strncmp(line+9,"200",3)||(used>12&&line[12]!=' '))return false;out.status=200;return true;}
  if(!used){done=(seen&(Length|Type))==(Length|Type)&&(!tts||(seen&(Hash|Rate|Channels|BitsPerSample))==(Hash|Rate|Channels|BitsPerSample));return done;}
  char* split=std::strchr(line,':');if(!split||split==line)return false;
  for(char* p=line;p<split;p++)if(!std::isalnum((unsigned char)*p)&&*p!='-')return false;
  *split++=0;while(*split==' '||*split=='\t')++split;
  char* end=split+std::strlen(split);while(end>split&&(end[-1]==' '||end[-1]=='\t'))*--end=0;
  if(equals_ascii(line,"Transfer-Encoding")||equals_ascii(line,"Content-Encoding"))return false;
  if(equals_ascii(line,"Content-Length")){uint32_t n=0;if(!once(Length)||!number(split,n)||!n||n>out.capacity)return false;length=n;return true;}
  if(equals_ascii(line,"Content-Type"))return once(Type)&&field(out.content_type,split);
  if(equals_ascii(line,"X-SHA256"))return once(Hash)&&field(out.sha256,split);
  if(equals_ascii(line,"X-Sample-Rate"))return once(Rate)&&number(split,out.sample_rate);
  if(equals_ascii(line,"X-Channels"))return once(Channels)&&number(split,out.channels);
  if(equals_ascii(line,"X-Bits-Per-Sample"))return once(BitsPerSample)&&number(split,out.bits);
  return true;
 }
public:
 size_t length=0;bool done=false;
 Header(RioVoiceHttpResponse& r,bool speech):out(r),tts(speech){}
 bool feed(uint8_t c){
  if(done||++total>8192)return false;
  if(cr){if(c!='\n'||!consume())return false;cr=false;used=0;return true;}
  if(c=='\r'){cr=true;return true;}
  if(c=='\n'||(c<32&&c!='\t')||c==127||used>=sizeof(line)-1)return false;
  line[used++]=char(c);return true;
 }
};
// Clock and I/O adapter are deliberately injectable for real deadline/cancel regression.
// read() is called only with available bytes and limited chunks; no blocking line reads.
template<class Io> bool receive(Io& io,RioVoiceHttpResponse& out,bool tts,uint32_t timeout){
 out.used=0;out.status=0;out.content_type[0]=0;out.sha256[0]=0;out.sample_rate=out.channels=out.bits=0;
 if(!out.data||!out.capacity||!timeout)return false;
 Header header(out,tts);const uint32_t begin=io.now();size_t received=0;
 while(!io.cancelled()&&uint32_t(io.now()-begin)<timeout){
  int n=io.available();if(n<=0){if(!io.connected())return false;io.wait();continue;}
  if(!header.done){
   uint8_t part[256];size_t chunk=size_t(n)<sizeof part?size_t(n):sizeof part;
   int got=io.read(part,chunk);if(got<=0||size_t(got)>chunk)return false;
   size_t i=0;for(;i<size_t(got)&&!header.done;i++)if(!header.feed(part[i]))return false;
   if(header.done){received=size_t(got)-i;if(received>header.length)return false;std::memcpy(out.data,part+i,received);}
  }else{
   size_t need=header.length-received;size_t chunk=size_t(n)<need?size_t(n):need;if(chunk>4096)chunk=4096;
   if(chunk){int got=io.read(out.data+received,chunk);if(got<=0||size_t(got)>chunk)return false;received+=size_t(got);}
  }
  if(header.done&&received==header.length){if(io.cancelled()||uint32_t(io.now()-begin)>=timeout)return false;out.used=received;return true;}
 }
 return false;
}
} // namespace rio_voice_http
