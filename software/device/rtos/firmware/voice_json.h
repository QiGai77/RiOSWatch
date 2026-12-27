#pragma once
#include <cstring>
#include <cstdint>
#include <cstdio>
namespace voice_json {
inline int hex(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?10+c-'a':c>='A'&&c<='F'?10+c-'A':-1;}
inline bool utf8(const char* s,size_t n,size_t& i,uint32_t& c){
 if(i>=n)return false;uint8_t a=(uint8_t)s[i++];if(a<128){c=a;return true;}
 unsigned k=0;uint32_t min=0;if(a>=0xc2&&a<=0xdf){k=1;min=128;c=a&31;}else if(a>=0xe0&&a<=0xef){k=2;min=2048;c=a&15;}else if(a>=0xf0&&a<=0xf4){k=3;min=65536;c=a&7;}else return false;
 while(k--){if(i>=n)return false;uint8_t b=(uint8_t)s[i++];if((b&192)!=128)return false;c=(c<<6)|(b&63);}
 return c>=min&&c<=0x10ffff&&!(c>=0xd800&&c<=0xdfff);
}
inline bool encode(uint32_t c,char* out,size_t cap,size_t& used){
 char b[4];unsigned n=0;if(!c)return false;
 if(c<128)b[n++]=(char)c;else if(c<2048){b[n++]=(char)(0xc0|(c>>6));b[n++]=(char)(0x80|(c&63));}
 else if(c<65536){b[n++]=(char)(0xe0|(c>>12));b[n++]=(char)(0x80|((c>>6)&63));b[n++]=(char)(0x80|(c&63));}
 else{b[n++]=(char)(0xf0|(c>>18));b[n++]=(char)(0x80|((c>>12)&63));b[n++]=(char)(0x80|((c>>6)&63));b[n++]=(char)(0x80|(c&63));}
 if(out){if(used+n>=cap)return false;memcpy(out+used,b,n);}used+=n;return true;
}
class Json {
 const char* s;size_t n,i=0;
 void ws(){while(i<n&&(s[i]==' '||s[i]=='\n'||s[i]=='\r'||s[i]=='\t'))++i;}
 bool lit(const char* l){size_t m=strlen(l);if(i+m>n||memcmp(s+i,l,m))return false;i+=m;return true;}
 bool uescape(uint32_t& c){
    if(i+4>n)return false;c=0;for(int j=0;j<4;++j){int h=hex(s[i++]);if(h<0)return false;c=c*16+h;}
    if(c>=0xd800&&c<=0xdbff){if(i+6>n||s[i++]!='\\'||s[i++]!='u')return false;uint32_t lo=0;for(int j=0;j<4;++j){int h=hex(s[i++]);if(h<0)return false;lo=lo*16+h;}if(lo<0xdc00||lo>0xdfff)return false;c=65536+((c-0xd800)<<10)+(lo-0xdc00);}
    return !(c>=0xdc00&&c<=0xdfff);
 }
 bool str(char* out,size_t cap){
    ws();if(i>=n||s[i++]!='"')return false;size_t k=0;
    while(i<n){if(s[i]=='"'){++i;if(out){if(k>=cap)return false;out[k]=0;}return true;}
      uint32_t c;if(s[i]=='\\'){++i;if(i>=n)return false;char e=s[i++];switch(e){
       case '"':case '\\':case '/':c=e;break;case 'b':c=8;break;case 'f':c=12;break;case 'n':c=10;break;case 'r':c=13;break;case 't':c=9;break;
       case 'u':if(!uescape(c))return false;break;default:return false;}}
      else{if((uint8_t)s[i]<32||!utf8(s,n,i,c))return false;}
      if(!encode(c,out,cap,k))return false;
    }return false;
 }
 bool num(uint32_t* value){
    ws();if(i>=n)return false;size_t start=i;bool neg=s[i]=='-';if(neg)++i;
    if(i>=n||s[i]<'0'||s[i]>'9')return false;
    uint64_t v=0;bool large=false;
    if(s[i]=='0')++i;else while(i<n&&s[i]>='0'&&s[i]<='9'){if(v>UINT32_MAX/10)large=true;else v=v*10+(s[i]-'0');++i;}
    bool integral=true;if(i<n&&s[i]=='.'){integral=false;++i;size_t x=i;while(i<n&&s[i]>='0'&&s[i]<='9')++i;if(i==x)return false;}
    if(i<n&&(s[i]=='e'||s[i]=='E')){integral=false;++i;if(i<n&&(s[i]=='+'||s[i]=='-'))++i;size_t x=i;while(i<n&&s[i]>='0'&&s[i]<='9')++i;if(i==x)return false;}
    if(value){if(neg||large||!integral||v>UINT32_MAX)return false;*value=(uint32_t)v;}
    return i>start;
 }
 bool skip(unsigned depth){
    ws();if(depth>12||i>=n)return false;char c=s[i];
    if(c=='"')return str(nullptr,0);
    if(c=='{'||c=='['){++i;ws();char end=c=='{'?'}':']';if(i<n&&s[i]==end){++i;return true;}
      for(;;){if(c=='{'){if(!str(nullptr,0))return false;ws();if(i>=n||s[i++]!=':')return false;}
        if(!skip(depth+1))return false;ws();if(i>=n)return false;if(s[i]==end){++i;return true;}if(s[i++]!=',')return false;}}
    if(c=='t')return lit("true");if(c=='f')return lit("false");if(c=='n')return lit("null");
    return num(nullptr);
 }
 public:
 Json(const uint8_t* p,size_t len):s((const char*)p),n(len){}
 bool reply(bool plan,char* text,size_t cap,bool& proposal){
    proposal=false;bool ok=false,has_ok=false,has_text=false,has_prop=false,has_duration=false;
    ws();if(i>=n||s[i++]!='{')return false;
    for(;;){ws();if(i>=n)return false;if(s[i]=='}'){++i;break;}char key[64];
      if(!str(key,sizeof key))return false;ws();if(i>=n||s[i++]!=':')return false;ws();
      if(!strcmp(key,"ok")){if(has_ok)return false;has_ok=true;if(lit("true"))ok=true;else if(!lit("false"))return false;}
      else if(!strcmp(key,"text")){if(has_text||!str(text,cap))return false;has_text=true;}
      else if(!strcmp(key,"proposal")&&plan){if(has_prop)return false;has_prop=true;ws();if(i<n&&s[i]=='{'){proposal=true;if(!skip(1))return false;}else if(!lit("null"))return false;}
      else if(!strcmp(key,"duration_ms")&&!plan){uint32_t duration;if(has_duration||!num(&duration)||duration>16000)return false;has_duration=true;}
      else if(!skip(1))return false;
      ws();if(i>=n)return false;if(s[i]=='}'){++i;break;}if(s[i++]!=',')return false;ws();if(i>=n||s[i]=='}')return false;
    }
    ws();if(i!=n||!has_ok||!ok||!has_text||!*text||(plan?!has_prop:!has_duration))return false;
    for(const char* t=text;*t;++t)if(!strchr(" \r\n\t",*t))return true;
    return false;
 }
};
class Builder {
 char* b;size_t cap,k=0;
 public:
 Builder(uint8_t* p,size_t n):b((char*)p),cap(n){b[0]=0;}
 bool append(const char* s){size_t n=strlen(s);if(n>=cap-k)return false;memcpy(b+k,s,n+1);k+=n;return true;}
 bool quote(const char* s,size_t max_chars=SIZE_MAX){
    if(!append("\""))return false;size_t n=strlen(s),i=0,chars=0;
    while(i<n&&chars<max_chars){size_t z=i;uint32_t c;if(!utf8(s,n,i,c)||!c)return false;++chars;
      if(c=='"'||c=='\\'){char esc[3]={'\\',(char)c,0};if(!append(esc))return false;}
      else if(c<32){char esc[7];snprintf(esc,sizeof esc,"\\u%04x",(unsigned)c);if(!append(esc))return false;}
      else{if(i-z>=cap-k)return false;memcpy(b+k,s+z,i-z);k+=i-z;b[k]=0;}}
    return append("\"");
 }
 size_t size()const{return k;}
};
}
