#pragma once
// Small, allocation-free UTF-8 helpers shared by watch UI and host.
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace rio_chat_text {
enum class Copy { Invalid, Complete, Truncated };
inline size_t codepoint(const char* p,uint32_t& cp){
 if(!p||!*p)return 0;
 auto* s=reinterpret_cast<const unsigned char*>(p);
 cp=s[0];size_t n=1;uint32_t min=0;
 if(cp<0x80)return n;
 if(cp>=0xc2&&cp<=0xdf){cp&=31;n=2;min=0x80;}
 else if(cp>=0xe0&&cp<=0xef){cp&=15;n=3;min=0x800;}
 else if(cp>=0xf0&&cp<=0xf4){cp&=7;n=4;min=0x10000;}
 else return 0;
 for(size_t i=1;i<n;++i){if(!s[i]||(s[i]&0xc0)!=0x80)return 0;cp=(cp<<6)|(s[i]&63);}
 return cp>=min&&cp<=0x10ffff&&!(cp>=0xd800&&cp<=0xdfff)?n:0;
}
inline bool hidden(uint32_t cp){
 return cp<0x20||cp==0x7f||(cp>=0x80&&cp<=0x9f)||
 (cp>=0x200b&&cp<=0x200f)||(cp>=0x2028&&cp<=0x202e)||
 (cp>=0x2060&&cp<=0x206f)||cp==0xfeff;
}
// Return the largest complete code-point prefix <= max bytes, never split UTF-8.
inline size_t prefix(const char* src,size_t max){
 if(!src)return 0;
 size_t n=0;
 while(src[n]){uint32_t cp;auto k=codepoint(src+n,cp);if(!k||k>max-n)break;n+=k;}
 return n;
}
// Sanitize line separators to spaces, reject hidden/control/invalid code points.
// Still validate the complete source after hitting capacity. Optionally mark
// truncation with ASCII dots guaranteed visible in both font configurations.
inline Copy copy(char* dest,size_t cap,const char* src,bool mark=false,bool trim=false,bool lines=false){
 if(!dest||!cap)return Copy::Invalid;dest[0]=0;
 if(!src)return Copy::Invalid;
 size_t n=0;bool truncated=false;
 for(auto p=src;*p;){
  uint32_t cp;size_t k=codepoint(p,cp);
  if(!k){dest[0]=0;return Copy::Invalid;}
  const char* from=p;p+=k;
  if(lines&&cp=='\n'&&n&&!truncated&&n+1<cap){dest[n++]='\n';continue;}
  if(cp=='\n'||cp=='\r'||cp=='\t'){from=" ";cp=' ';k=1;}
  if(hidden(cp)){dest[0]=0;return Copy::Invalid;}
  if(trim&&!n&&!truncated&&cp==' ')continue;
  if(truncated||k>=cap-n){truncated=true;continue;}
  std::memcpy(dest+n,from,k);n+=k;
 }
 dest[n]=0;
 if(truncated&&mark&&cap>=4){n=prefix(dest,cap-4);std::memcpy(dest+n,"...",3);n+=3;dest[n]=0;}
 if(trim)while(n&&dest[n-1]==' ')dest[--n]=0;
 return truncated?Copy::Truncated:Copy::Complete;
}
}
