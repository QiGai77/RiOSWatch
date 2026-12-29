#include "rio_voice_esp.h"
#include "rio_esp_gateway.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "rio_voice_http.h"
#include <esp_heap_caps.h>
#include <mbedtls/sha256.h>
#include <new>
#include <cstring>
#include <ctime>
#include <cctype>
#include <cstdio>
#include <cstdlib>
struct RioVoiceEsp {char origin[160],ca[4096],token[257];};
namespace {
template<size_t N> bool copy(char(&dst)[N],const char* s){if(!s)return false;size_t n=strnlen(s,N);if(n>=N)return false;memcpy(dst,s,n+1);return n!=0;}
bool origin_ok(const char* u){
 if(strncmp(u,"https://",8))return false;const char* p=u+8,*first=p;
 for(;*p&&*p!=':';++p)if(!isalnum((unsigned char)*p)&&*p!='.'&&*p!='-')return false;
 if(p==first||p[-1]=='.'||p[-1]=='-')return false;
 if(*p==':'){++p;unsigned port=0;if(!*p)return false;for(;*p;++p){if(!isdigit((unsigned char)*p)||port>6553)return false;port=port*10+(*p-'0');}if(!port||port>65535)return false;}
 return !*p;
}
bool fixed_endpoint(const RioVoiceHttpRequest& r){
 if(!r.path||!r.content_type||!r.request_id||!r.body||!r.body_size||!r.remote_epoch)return false;
 size_t n=strnlen(r.request_id,81);if(n<1||n>80)return false;
 for(size_t i=0;i<n;i++)if(!isalnum((unsigned char)r.request_id[i])&&!strchr("_.-",r.request_id[i]))return false;
 if(!strcmp(r.path,"/v1/asr"))return !strcmp(r.content_type,"audio/wav")&&r.body_size<=RIO_VOICE_CAPTURE_MAX;
 return (!strcmp(r.path,"/v1/plan")||!strcmp(r.path,"/v1/tts"))&&!strcmp(r.content_type,"application/json")&&r.body_size<=RIO_VOICE_WORK_BYTES/2;
}
struct WorkerIo {
 WiFiClientSecure& client;RioVoiceCancelCheck cancel;void* context;
 bool cancelled(){return cancel&&cancel(context);}
 uint32_t now(){return millis();} void wait(){delay(5);}
 int available(){return client.available();} bool connected(){return client.connected();}
 int read(uint8_t* p,size_t n){return client.read(p,n);}
 bool send(const uint8_t* p,size_t n,uint32_t begin){
  while(n){if(cancelled()||uint32_t(now()-begin)>=15000)return false;
   size_t chunk=n>4096?4096:n;if(client.write(p,chunk)!=chunk)return false;p+=chunk;n-=chunk;}
  return !cancelled()&&uint32_t(now()-begin)<15000;
 }
};
void wipe(void* p,size_t n){volatile uint8_t* q=(volatile uint8_t*)p;while(n--)*q++=0;}
}
RioVoiceEsp* rio_voice_esp_create(const RioVoiceEspConfig& c){
 auto* x=new(std::nothrow) RioVoiceEsp{};if(!x)return nullptr;
 if(!copy(x->origin,c.https_origin)||!origin_ok(x->origin)||!copy(x->ca,c.ca_pem)||!strstr(x->ca,"-----BEGIN CERTIFICATE-----")||!strstr(x->ca,"-----END CERTIFICATE-----")||!copy(x->token,c.bearer_token)||strlen(x->token)<24){wipe(x,sizeof *x);delete x;return nullptr;}
 for(const char* p=x->token;*p;p++)if((unsigned char)*p<33||(unsigned char)*p>126){wipe(x,sizeof *x);delete x;return nullptr;}
 return x;
}
void rio_voice_esp_destroy(RioVoiceEsp* x){if(x){wipe(x,sizeof *x);delete x;}}
bool rio_voice_esp_ready(void* x){return x&&WiFi.status()==WL_CONNECTED&&time(nullptr)>=1704067200;}
bool rio_voice_esp_http(void* ctx,const RioVoiceHttpRequest* r,RioVoiceHttpResponse* out,RioVoiceCancelCheck cancel,void* cc){
 auto* x=(RioVoiceEsp*)ctx;if(!x||!r||!out||!out->data||!out->capacity||!fixed_endpoint(*r)||!rio_voice_esp_ready(x)||(cancel&&cancel(cc)))return false;
 // Origin and token were validated at creation; all paths/content types are fixed.
 // Establish TLS with CA + hostname validation, without redirect or plaintext fallback.
 char host[160];const char* authority=x->origin+8;const char* colon=std::strchr(authority,':');
 size_t host_size=colon?size_t(colon-authority):std::strlen(authority);
 if(!host_size||host_size>=sizeof host)return false;
 std::memcpy(host,authority,host_size);host[host_size]=0;
 uint16_t port=colon?uint16_t(std::strtoul(colon+1,nullptr,10)):443;
 WiFiClientSecure client;client.setCACert(x->ca);client.setHandshakeTimeout(7);
 WorkerIo io{client,cancel,cc};
 if(!client.connect(host,port,7000)||io.cancelled()){client.stop();return false;}
 char request[896];int count=std::snprintf(request,sizeof request,
   "POST %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nX-RIO-Session: %lu\r\nX-Request-ID: %s\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n",
   r->path,authority,x->token,r->content_type,(unsigned long)r->body_size,(unsigned long)r->remote_epoch,r->request_id);
 uint32_t begin=io.now();bool sent=count>0&&size_t(count)<sizeof request&&io.send((const uint8_t*)request,size_t(count),begin);
 wipe(request,sizeof request);
 if(!sent||!io.send(r->body,r->body_size,begin)){client.stop();if(!io.cancelled()&&!std::strcmp(r->path,"/v1/plan"))rio_esp_gateway_refresh();return false;}
 // The 30/45-second service deadline remains; cancellation is inspected every 5 ms
 // while waiting for bytes, wholly inside this worker. TLS connect, handshake and
 // individual writes still have their own bounded waits. Cancellation is local; it
 // cannot retract a request that has already reached the gateway.
 bool ok=rio_voice_http::receive(io,*out,!std::strcmp(r->path,"/v1/tts"),!std::strcmp(r->path,"/v1/plan")?45000:30000);
 client.stop();
 if(!io.cancelled()&&!std::strcmp(r->path,"/v1/plan"))rio_esp_gateway_refresh();
 return ok&&!io.cancelled();
}
bool rio_voice_esp_sha256(const uint8_t* p,size_t n,uint8_t out[32]){return p&&out&&mbedtls_sha256(p,n,out,0)==0;}
bool rio_voice_esp_allocate(bool with_sound,uint8_t** a,size_t* as,uint8_t** w,size_t* ws){
 if(!a||!as||!w||!ws)return false;*a=nullptr;*w=nullptr;*as=*ws=0;
 size_t an=with_sound?RIO_VOICE_PLAYBACK_MAX:RIO_VOICE_CAPTURE_MAX;
 auto* audio=(uint8_t*)heap_caps_malloc(an,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 auto* work=(uint8_t*)heap_caps_malloc(RIO_VOICE_WORK_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!audio||!work){if(audio)heap_caps_free(audio);if(work)heap_caps_free(work);return false;}
 *a=audio;*as=an;*w=work;*ws=RIO_VOICE_WORK_BYTES;return true;
}
void rio_voice_esp_free(uint8_t* a,size_t an,uint8_t* w,size_t wn){if(a){wipe(a,an);heap_caps_free(a);}if(w){wipe(w,wn);heap_caps_free(w);}}
