#include "rio_voice.h"
#include "voice_json.h"
#include <atomic>
#include <cstring>
#include <cstdio>
#include <new>
#include <algorithm>
namespace {
enum Phase:int{Idle,Reserved,Start,Capture,Limit,Process};
constexpr size_t HALF=RIO_VOICE_WORK_BYTES/2;
void wipe(void* p,size_t n){volatile uint8_t* b=(volatile uint8_t*)p;while(n--)*b++=0;}
bool bounded(const char* s,size_t max){return s&&strnlen(s,max+1)<=max;}
bool eq(const char* a,const char* b){return !strcmp(a,b);}
void put16(uint8_t* p,uint16_t n){p[0]=uint8_t(n);p[1]=uint8_t(n>>8);}
void put32(uint8_t* p,uint32_t n){put16(p,uint16_t(n));put16(p+2,uint16_t(n>>16));}
void wav(uint8_t* p,uint32_t bytes,uint32_t rate){
 memcpy(p,"RIFF",4);put32(p+4,bytes+36);memcpy(p+8,"WAVEfmt ",8);put32(p+16,16);
 put16(p+20,1);put16(p+22,1);put32(p+24,rate);put32(p+28,rate*2);put16(p+32,2);put16(p+34,16);
 memcpy(p+36,"data",4);put32(p+40,bytes);
}
bool content(const char* p,const char* type){if(!bounded(p,63))return false;size_t n=strlen(type);return !strncmp(p,type,n)&&(p[n]==0||p[n]==';');}
}
struct RioVoice{
 RioVoiceConfig c{};char voice[8]{},transcript[RIO_VOICE_TEXT_MAX+1]{},reply[RIO_VOICE_TEXT_MAX+1]{};
 std::atomic<int> phase{Idle};std::atomic<bool> release{false},cancel{false};
 std::atomic<uint32_t> local{0},turn{0},remote{0},last_epoch{0},last_turn{0};
 bool mic_open=false,speaker_open=false,approval=false;uint32_t started=0,limit_at=0;size_t samples=0,used_audio=0;
};
namespace {
bool stopped(void* x){return ((RioVoice*)x)->cancel.load(std::memory_order_acquire);}
void notify(RioVoice* v,RioVoiceStatus s,const char* status,const char* text=nullptr){
 if(v->c.bsp.event){RioVoiceEvent e{v->local.load(),v->turn.load(),v->remote.load(),s,status,text?text:"",v->approval};v->c.bsp.event(v->c.bsp.ctx,&e);}
}
void end_mic(RioVoice* v){if(v->mic_open){v->mic_open=false;v->c.bsp.capture_end(v->c.bsp.ctx);}}
void end_speaker(RioVoice* v,bool stop){if(v->speaker_open){v->speaker_open=false;v->c.bsp.playback_end(v->c.bsp.ctx,stop);}}
void finish(RioVoice* v,RioVoiceStatus s,const char* msg,const char* text=nullptr){
 end_mic(v);end_speaker(v,s!=RIO_VOICE_DONE);
 // Publish terminal identity only once cleanup has released the voice core.
 // Snapshot identities first: a UI producer may reserve the next turn after
 // Idle. Only this worker touches the text buffers, and its callback is
 // synchronous, so they remain valid through notification.
 RioVoiceEvent event{v->local.load(),v->turn.load(),v->remote.load(),s,msg,text?text:"",v->approval};
 if(v->used_audio)wipe(v->c.audio,v->used_audio);wipe(v->c.work,RIO_VOICE_WORK_BYTES);
 v->samples=v->used_audio=0;v->approval=false;
 if(v->c.bsp.event)v->c.bsp.event(v->c.bsp.ctx,&event);
 wipe(v->transcript,sizeof v->transcript);wipe(v->reply,sizeof v->reply);
 v->phase.store(Idle,std::memory_order_release);
}
bool has_speaker(RioVoice* v){return v->c.bsp.playback_begin&&v->c.bsp.playback_write&&v->c.bsp.playback_end&&v->c.sha256&&v->c.audio_capacity>=RIO_VOICE_PLAYBACK_MAX;}
void rid(RioVoice* v,const char* op,char (&id)[80]){
 snprintf(id,sizeof id,"rv-%08lx-%08lx-%08lx-%s",(unsigned long)v->c.boot_nonce,(unsigned long)v->local.load(),(unsigned long)v->turn.load(),op);
}
bool http(RioVoice* v,const char* path,const char* type,const char* id,const uint8_t* body,size_t n,RioVoiceHttpResponse& response,bool* attempted=nullptr){
 if(stopped(v)||!v->c.ready(v->c.transport_ctx))return false;
 RioVoiceHttpRequest req{path,type,id,v->remote.load(),body,n};
 const auto* original=response.data;size_t capacity=response.capacity;
 if(attempted)*attempted=true;
 bool ok=v->c.http(v->c.transport_ctx,&req,&response,stopped,v);
 return ok&&!stopped(v)&&response.status==200&&response.data==original&&response.capacity==capacity&&response.used>0&&response.used<=capacity;
}
void fail(RioVoice* v,const char* s){finish(v,stopped(v)?RIO_VOICE_CANCELLED:RIO_VOICE_ERROR,stopped(v)?"Voice stopped":s);}
bool json_body(RioVoice* v,voice_json::Builder& b,const char* id,const char* text,bool tts){
 char head[150];snprintf(head,sizeof head,"{\"request_id\":\"%s\",\"session_epoch\":%lu,\"%s\":",id,(unsigned long)v->remote.load(),tts?"text":"message");
 if(!b.append(head)||!b.quote(text))return false;
 if(tts)return b.append(",\"voice_id\":\"")&&b.append(v->voice)&&b.append("\",\"format\":\"pcm\"}");
 char tail[80];snprintf(tail,sizeof tail,",\"conversation_id\":\"rio-%08lx-%08lx\"}",(unsigned long)v->c.boot_nonce,(unsigned long)v->local.load());return b.append(tail);
}
bool integrity(RioVoice* v,const RioVoiceHttpResponse& r){
 if(!content(r.content_type,"application/octet-stream")||r.sample_rate!=24000||r.channels!=1||r.bits!=16||r.used%2||
    !bounded(r.sha256,64)||strlen(r.sha256)!=64)return false;
 uint8_t actual[32];if(!v->c.sha256(r.data,r.used,actual))return false;
 unsigned delta=0;for(unsigned i=0;i<32;++i){int a=voice_json::hex(r.sha256[i*2]),b=voice_json::hex(r.sha256[i*2+1]);if(a<0||b<0)return false;delta|=actual[i]^(a*16+b);}return delta==0;
}
void process(RioVoice* v){
 end_mic(v);if(stopped(v)){fail(v,"Voice stopped");return;}
 if(!v->samples){fail(v,"No audio captured");return;}
 uint8_t* body=v->c.work;uint8_t* response_body=v->c.work+HALF;
 char id[80];rid(v,"asr",id);wav(v->c.audio,(uint32_t)(v->samples*2),v->c.sample_rate);
 notify(v,RIO_VOICE_TRANSCRIBING,"Transcribing");
 RioVoiceHttpResponse asr{};asr.data=response_body;asr.capacity=HALF;
 if(!http(v,"/v1/asr","audio/wav",id,v->c.audio,v->samples*2+44,asr)||!content(asr.content_type,"application/json")){fail(v,"Voice service unavailable (ASR)");return;}
 bool ignored=false;if(!voice_json::Json(response_body,asr.used).reply(false,v->transcript,sizeof v->transcript,ignored)){fail(v,"Invalid ASR response");return;}
 wipe(v->c.audio,v->used_audio);v->used_audio=0;
 if(stopped(v)){fail(v,"Voice stopped");return;}
 notify(v,RIO_VOICE_PLANNING,"Planning",v->transcript);
 rid(v,"plan",id);voice_json::Builder plan(body,HALF);
 if(!json_body(v,plan,id,v->transcript,false)){fail(v,"Transcript too long");return;}
 RioVoiceHttpResponse response{};response.data=response_body;response.capacity=HALF;
 bool attempted=false;
 if(!http(v,"/v1/plan","application/json",id,body,plan.size(),response,&attempted)||!content(response.content_type,"application/json")||
    !voice_json::Json(response_body,response.used).reply(true,v->reply,sizeof v->reply,v->approval)){
  // A plan may have executed a fast-path reminder or opened an approval
  // before its response was lost. Never claim it did not run or replay it.
  v->approval=false;
  if(attempted&&!stopped(v))finish(v,RIO_VOICE_ERROR,"Plan outcome unconfirmed; check Tasks or schedules");
  else fail(v,"Agent plan unavailable");
  return;
 }
 if(stopped(v)){fail(v,"Voice stopped");return;}
 if(!has_speaker(v)){finish(v,RIO_VOICE_DONE,v->approval?"Awaiting approval (audio unavailable)":"Reply ready (audio unavailable)",v->reply);return;}
 // Chunk on UTF-8 codepoint boundaries. Every chunk fits the 192-byte watch
 // subtitle field and is independently spoken. No truncation at TTS 512 chars.
 const char* p=v->reply;size_t remain=strlen(p);unsigned seq=0;
 char chunk[184]{};int16_t samples[512];
 while(remain){
   if(stopped(v)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);fail(v,"Voice stopped");return;}
   size_t cursor=0,last=0,last_break=0;
   while(cursor<remain){
    size_t begin=cursor;uint32_t cp=0;
    if(!voice_json::utf8(p,remain,cursor,cp)||!cp){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);fail(v,"Invalid reply encoding");return;}
    if(cursor>sizeof chunk-1){cursor=begin;break;}
    last=cursor;
    if(cp=='.'||cp=='!'||cp=='?'||cp==0x3002||cp==0xff01||cp==0xff1f||cp==0x0a||cp==';'||cp==0xff1b)last_break=cursor;
   }
   size_t n=(remain>last&&last_break>=96)?last_break:last;
   if(!n||++seq>48){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);finish(v,RIO_VOICE_ERROR,"Reply too long for audio",v->reply);return;}
   memcpy(chunk,p,n);chunk[n]=0;p+=n;remain-=n;
   bool blank=true;for(size_t i=0;i<n;i++)if(!strchr(" \r\n\t",chunk[i])){blank=false;break;}
   if(blank)continue;
   // Unique idempotency key per segment; never reuse one ID for different text.
   char op[16];snprintf(op,sizeof op,"tts-%u",seq);rid(v,op,id);
   voice_json::Builder speech(body,HALF);
   if(!json_body(v,speech,id,chunk,true)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);finish(v,RIO_VOICE_ERROR,v->approval?"Awaiting approval; audio unavailable":"Reply ready; audio unavailable",v->reply);return;}
   notify(v,RIO_VOICE_PLANNING,"Preparing audio",chunk);
   RioVoiceHttpResponse tts{};tts.data=v->c.audio;tts.capacity=RIO_VOICE_PLAYBACK_MAX;
   v->used_audio=RIO_VOICE_PLAYBACK_MAX;
   if(!http(v,"/v1/tts","application/json",id,body,speech.size(),tts)||!integrity(v,tts)){
    wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);
    if(stopped(v))fail(v,"Voice stopped");
    else finish(v,RIO_VOICE_ERROR,v->approval?"Awaiting approval; audio failed":"Reply ready; audio failed",v->reply);
    return;
   }
   if(stopped(v)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);fail(v,"Voice stopped");return;}
   if(!v->c.bsp.playback_begin(v->c.bsp.ctx,24000,tts.used/2)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);finish(v,RIO_VOICE_ERROR,"Reply ready; audio output unavailable",v->reply);return;}
   v->speaker_open=true;notify(v,RIO_VOICE_SPEAKING,v->approval?"Awaiting approval":"Speaking",chunk);
   size_t i=0;
   while(i<tts.used){
    if(stopped(v)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);fail(v,"Voice stopped");return;}
    size_t count=std::min<size_t>((tts.used-i)/2,512);
    for(size_t j=0;j<count;j++){uint16_t q=(uint16_t)v->c.audio[i]|((uint16_t)v->c.audio[i+1]<<8);samples[j]=(int16_t)q;i+=2;}
    if(!v->c.bsp.playback_write(v->c.bsp.ctx,samples,count)){wipe(samples,sizeof samples);wipe(chunk,sizeof chunk);
     if(stopped(v))fail(v,"Voice stopped");
     else finish(v,RIO_VOICE_ERROR,v->approval?"Awaiting approval; audio output interrupted":"Reply ready; audio output interrupted",v->reply);
     return;}
   }
   end_speaker(v,false);
   // Wipe exactly the full response buffer before another segment can reuse it.
   wipe(v->c.audio,v->used_audio);v->used_audio=0;
 }
 wipe(samples,sizeof samples);
 if(stopped(v)){wipe(chunk,sizeof chunk);fail(v,"Voice stopped");return;}
 finish(v,RIO_VOICE_DONE,v->approval?"Awaiting approval":"Reply ready",v->reply);wipe(chunk,sizeof chunk);
}
}
extern "C" {
RioVoice* rio_voice_create(const RioVoiceConfig* c){
 if(!c||!c->boot_nonce||(c->sample_rate!=16000&&c->sample_rate!=24000)||!bounded(c->voice_id,7)||
    !(eq(c->voice_id,"stella")||eq(c->voice_id,"tide"))||!c->bsp.now_ms)return nullptr;
 if(c->audio&&c->work){uintptr_t a=(uintptr_t)c->audio,b=(uintptr_t)c->work;
   if(a>UINTPTR_MAX-c->audio_capacity||b>UINTPTR_MAX-c->work_capacity||
      !(a+c->audio_capacity<=b||b+c->work_capacity<=a))return nullptr;}
 RioVoice* v=new(std::nothrow) RioVoice;if(!v)return nullptr;v->c=*c;strcpy(v->voice,c->voice_id);v->c.voice_id=v->voice;return v;
}
void rio_voice_destroy(RioVoice* v){if(v&&v->phase.load()==Idle){wipe(v->voice,sizeof v->voice);delete v;}}
RioVoiceStartResult rio_voice_ptt_start(RioVoice* v,uint32_t epoch,uint32_t id,uint32_t remote){
 if(!v||!epoch||!id||!remote)return RIO_VOICE_INVALID;
 if(!v->c.http||!v->c.ready||!v->c.audio||v->c.audio_capacity<44+v->c.sample_rate*2*15||
    !v->c.work||v->c.work_capacity<RIO_VOICE_WORK_BYTES||!v->c.bsp.capture_begin||!v->c.bsp.capture_read||!v->c.bsp.capture_end||
    !v->c.ready(v->c.transport_ctx))return RIO_VOICE_UNAVAILABLE;
 uint32_t last=v->last_epoch.load();if(epoch<last||(epoch==last&&id<=v->last_turn.load()))return RIO_VOICE_STALE_TURN;
 int expected=Idle;if(!v->phase.compare_exchange_strong(expected,Reserved))return RIO_VOICE_BUSY;
 v->cancel=false;v->release=false;v->local=epoch;v->turn=id;v->remote=remote;v->last_epoch=epoch;v->last_turn=id;
 v->phase.store(Start,std::memory_order_release);return RIO_VOICE_STARTED;
}
bool rio_voice_ptt_release(RioVoice* v,uint32_t epoch,uint32_t id){
 if(!v||v->phase.load()==Idle||v->local.load()!=epoch||v->turn.load()!=id)return false;
 v->release.store(true,std::memory_order_release);return true;
}
bool rio_voice_stop(RioVoice* v,uint32_t epoch,uint32_t id){
 if(!v||v->phase.load()==Idle||v->local.load()!=epoch||v->turn.load()!=id)return false;
 v->cancel.store(true,std::memory_order_release);return true;
}
bool rio_voice_busy(const RioVoice* v){return v&&v->phase.load()!=Idle;}
void rio_voice_worker_poll(RioVoice* v){
 if(!v)return;int p=v->phase.load(std::memory_order_acquire);if(p==Idle||p==Reserved||p==Process)return;
 if(stopped(v)){fail(v,"Voice stopped");return;}
 uint32_t now=v->c.bsp.now_ms(v->c.bsp.ctx);
 if(p==Start){
   if(v->release.load()){fail(v,"No audio captured");return;}
   if(!v->c.ready(v->c.transport_ctx)||!v->c.bsp.capture_begin(v->c.bsp.ctx,v->c.sample_rate)){fail(v,"Microphone unavailable");return;}
   v->mic_open=true;v->started=now;v->samples=0;v->used_audio=44;v->phase.store(Capture);notify(v,RIO_VOICE_LISTENING,"Listening");return;
 }
 if(v->release.load()){v->phase.store(Process);process(v);return;}
 if(p==Limit){if(now-v->limit_at>30000)fail(v,"Recording expired");return;}
 size_t max=(size_t)v->c.sample_rate*15;
 if(now-v->started>=15000||v->samples>=max){end_mic(v);v->limit_at=now;v->phase.store(Limit);notify(v,RIO_VOICE_LIMIT_WAIT_RELEASE,"15-second limit: release to send");return;}
 int16_t chunk[512];size_t n=std::min<size_t>(512,max-v->samples);
 int got=v->c.bsp.capture_read(v->c.bsp.ctx,chunk,n);
 if(got<0||(size_t)got>n){wipe(chunk,sizeof chunk);fail(v,"Microphone read failed");return;}
 for(int j=0;j<got;j++)put16(v->c.audio+44+(v->samples+j)*2,(uint16_t)chunk[j]);
 wipe(chunk,sizeof chunk);v->samples+=(size_t)got;v->used_audio=44+v->samples*2;
}
}
