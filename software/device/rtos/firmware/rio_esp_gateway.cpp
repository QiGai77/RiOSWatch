#include "rio_esp_gateway.h"
#include "rio_wire.h"
#include "rio_doc_wire.h"
#include "rio_gateway_routes.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <atomic>
#include <memory>
#include <new>
#include <time.h>
#include <ctype.h>
#include <cctype>
#include <esp_heap_caps.h>
#include <mbedtls/sha256.h>
namespace {
struct Config {char ssid[33],password[65],origin[160],ca[4096],token[257];};
struct Event {uint32_t remote,local,task,nonce,generation;bool resume,approval;char digest[65];RioAction action;uint32_t parent;char key[65];uint8_t volume;bool playing,paused;RioDocRequest document;};
struct Result {enum Type:uint8_t{Lost,Snap,Ack} type;uint32_t generation;rio_wire::Snap snap;Event event;bool accepted,unconfirmed;};
Config cfg{};
QueueHandle_t events=nullptr,results=nullptr,previews=nullptr,watches=nullptr,documents=nullptr,chatq=nullptr,chat_replies=nullptr,cancelq=nullptr,wakeq=nullptr,doc_events=nullptr,control_events=nullptr,weather_events=nullptr;
struct ChatJob {uint32_t local,generation,remote,turn;char text[513];bool profile=false;uint32_t action_id=0,action_origin=0;};
struct ChatReply {uint32_t local,generation,remote,turn;bool ok;char text[RIO_CHAT_TEXT],status[64];};
struct CancelJob {uint32_t remote;uint8_t tries;char rid[80];};
bool push(const Result& r);
struct ParserDeleter {void operator()(rio_wire::Parser* p)const{if(p){p->~Parser();heap_caps_free(p);}}};
using ParserPtr=std::unique_ptr<rio_wire::Parser,ParserDeleter>;
ParserPtr make_parser(const char* body,size_t size){
 // External RAM is preferred for the 16KiB token array; fallback keeps
 // the basic task link usable on targets without configured PSRAM.
 void* mem=heap_caps_malloc(sizeof(rio_wire::Parser),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!mem)mem=heap_caps_malloc(sizeof(rio_wire::Parser),MALLOC_CAP_8BIT);
 return ParserPtr(mem?new(mem) rio_wire::Parser(body,size):nullptr);
}
struct DocReply {uint32_t generation,remote;rio_doc_wire::Result info;uint8_t* pixels;};
void free_doc(DocReply* d){if(d){heap_caps_free(d->pixels);heap_caps_free(d);}}
void drain_docs(){if(!documents)return;DocReply* d=nullptr;while(xQueueReceive(documents,&d,0)==pdPASS)free_doc(d);}
void publish_doc(DocReply* d){drain_docs();if(xQueueSend(documents,&d,0)!=pdPASS)free_doc(d);}
constexpr size_t PREVIEW_BYTES=160u*160u*2u;
struct Preview {uint32_t generation,remote,local,task,id,nonce;bool ok;uint8_t* pixels;};
void drain_previews(){if(!previews)return;Preview p{};while(xQueueReceive(previews,&p,0)==pdPASS)heap_caps_free(p.pixels);}
void publish_preview(Preview p){drain_previews();if(xQueueSend(previews,&p,0)!=pdPASS)heap_caps_free(p.pixels);}

struct Services {uint32_t generation,epoch,seq;rio_wire::Watch value;};
rio_wire::RemoteID visible[RIO_MAX_NOTIFICATIONS+RIO_MAX_TRACKS+1]{};
uint8_t visible_count=0;uint32_t service_seq=0;bool music_paused=false;
template<class T> void drain(QueueHandle_t queue){if(!queue)return;T* p=nullptr;while(xQueueReceive(queue,&p,0)==pdPASS)heap_caps_free(p);}
template<class T> void publish(QueueHandle_t queue,T* p){drain<T>(queue);if(xQueueSend(queue,&p,0)!=pdPASS)heap_caps_free(p);}
std::atomic<bool> manual_retry{false};
std::atomic<bool> live{false},worker_running{false},chat_worker_running{false};
// The auxiliary worker must also respect a priority request already
// removed from control_events. The queue alone cannot represent in-flight work.
std::atomic<bool> control_inflight{false};
struct ControlFlight {
 bool active=false;
 ~ControlFlight(){if(active)control_inflight.store(false);}
};
bool take_control_or_event(Event& event,bool& priority){
 // Publish before popping to avoid an empty-queue observation hiding work.
 control_inflight.store(true);
 priority=xQueueReceive(control_events,&event,0)==pdPASS;
 if(priority)return true;
 control_inflight.store(false);
 return xQueueReceive(events,&event,0)==pdPASS;
}
std::atomic<uint32_t> generation{0},chat_active_turn{0},transport_generation{0};
uint32_t local_epoch=0,remote_epoch=0,applied_seq=0,seen_generation=0,retained_remote_epoch=0;
uint32_t next_generation(bool preserve){transport_generation.store(preserve?generation.load()+1:0);return generation.fetch_add(1)+1;}
RioEspVoiceHook voice_hook=nullptr;void* voice_ctx=nullptr;
uint32_t request_tag=0,proposal_id=0,approval_nonce=0,phone_nonce=0;char proposal_digest[65]{};
bool running=false;
void wake_gateway(){if(wakeq){uint8_t flag=1;(void)xQueueSend(wakeq,&flag,0);}}
BaseType_t enqueue_event(const Event& e,bool priority=false){
 auto q=priority?control_events:events;if(!q)return pdFAIL;
 auto rc=xQueueSend(q,&e,0);if(rc==pdPASS)wake_gateway();return rc;
}
void reset_events(){if(events)xQueueReset(events);if(control_events)xQueueReset(control_events);if(weather_events)xQueueReset(weather_events);}

void wait_gateway(uint32_t ms){uint8_t flag=0;auto ticks=pdMS_TO_TICKS(ms);if(!ticks)ticks=1;if(wakeq)(void)xQueueReceive(wakeq,&flag,ticks);else vTaskDelay(ticks);}
bool chat_current(const ChatJob* job){return live.load()&&(!job||(job->generation==generation.load()&&job->turn==chat_active_turn.load()));}
void chat_request_id(uint32_t local,uint32_t turn,char (&rid)[80]){
 snprintf(rid,sizeof rid,"mcu-chat-%08lx-%08lx-%08lx",(unsigned long)request_tag,(unsigned long)local,(unsigned long)turn);
}
bool queue_cancel(uint32_t remote,const char* rid){
 if(!cancelq||!live.load()||!remote||!rid||!*rid||strnlen(rid,80)>=80)return false;
 for(const char* p=rid;*p;++p)if(!isalnum((unsigned char)*p)&&!strchr("_.-",*p))return false;
 CancelJob e{};e.remote=remote;strcpy(e.rid,rid);bool queued=xQueueSend(cancelq,&e,0)==pdPASS;if(queued)wake_gateway();return queued;
}
void stop_chat(){
 uint32_t turn=chat_active_turn.exchange(0);
 if(chatq)xQueueReset(chatq);
 if(turn&&remote_epoch){char rid[80];chat_request_id(local_epoch,turn,rid);(void)queue_cancel(remote_epoch,rid);}
}
template<size_t N> bool copy(char(&dst)[N],const char* src){if(!src)return false;size_t n=strnlen(src,N);if(n>=N)return false;memcpy(dst,src,n+1);return true;}
bool valid_origin(const char* u){
 if(strncmp(u,"https://",8))return false;const char* p=u+8;const char* first=p;
 for(;*p&&*p!=':';++p){if(!isalnum((unsigned char)*p)&&*p!='.'&&*p!='-')return false;}
 if(p==first||p[-1]=='.'||p[-1]=='-')return false;
 if(*p==':'){++p;unsigned port=0;if(!*p)return false;for(;*p;p++){if(!isdigit((unsigned char)*p)||port>6553)return false;port=port*10+(*p-'0');}if(!port||port>65535)return false;}
 return !*p;
}
class BoundedStream:public Stream {
 char* buffer;size_t maxlen;const ChatJob* chat;
public:
 size_t used=0;bool overflow=false;
 BoundedStream(char* p,size_t n,const ChatJob* job=nullptr):buffer(p),maxlen(n),chat(job){}
 size_t write(uint8_t v)override{return write(&v,1);}
 size_t write(const uint8_t* data,size_t n)override{if(!chat_current(chat)||n>maxlen-used){overflow=true;return 0;}memcpy(buffer+used,data,n);used+=n;return n;}
 int available()override{return 0;}int read()override{return -1;}int peek()override{return -1;}void flush()override{}
};
bool media_type_is(const char* value,const char* type){
 if(!value||!type)return false;
 while(*type){if(!*value||std::tolower((unsigned char)*value++)!=std::tolower((unsigned char)*type++))return false;}
 while(*value==' '||*value=='\t')++value;return !*value||*value==';';
}
bool http(const char* path,const char* body,char* response,size_t& bytes,int& status,uint32_t epoch=0,size_t limit=rio_wire::TASK_BODY,bool binary=false,rio_doc_wire::Result* document=nullptr,uint32_t timeout_ms=0,bool allow_error_json=false,const ChatJob* chat=nullptr,bool* attempted=nullptr,bool* read_timeout=nullptr){
 if(read_timeout)*read_timeout=false;
 if(!chat_current(chat)||WiFi.status()!=WL_CONNECTED||time(nullptr)<1704067200)return false;
 WiFiClientSecure client;client.setCACert(cfg.ca);client.setHandshakeTimeout(timeout_ms&&timeout_ms<7000?3:7);
 HTTPClient h;h.setConnectTimeout(timeout_ms&&timeout_ms<7000?timeout_ms:7000);h.setTimeout(timeout_ms?timeout_ms:(document?35000:7000));h.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);h.setReuse(false);
 String url=String(cfg.origin)+path;if(!h.begin(client,url))return false;
 const char* keys[]={"Content-Type","X-SHA256","X-Width","X-Height","X-RIO-Session","X-Task-ID","X-Attachment-ID","X-Page","X-Pages","X-Zoom","X-Tile-X","X-Tile-Y"};h.collectHeaders(keys,12);
 h.addHeader("Authorization",String("Bearer ")+cfg.token);if(epoch)h.addHeader("X-RIO-Session",String(epoch));
 if(!chat_current(chat)){h.end();return false;}
 if(body){h.addHeader("Content-Type","application/json");if(attempted)*attempted=true;status=h.POST((uint8_t*)body,strlen(body));}
 else status=h.GET();
 if(read_timeout&&status==HTTPC_ERROR_READ_TIMEOUT)*read_timeout=true;
 if(!chat_current(chat)||(status!=200&&!(allow_error_json&&status>=400&&status<600))||!media_type_is(h.header("Content-Type").c_str(),binary?"application/octet-stream":"application/json")){h.end();return false;}
 String sha=h.header("X-SHA256");
 if(binary&&!document&&!rio_wire::preview_meta(h.header("X-Width").c_str(),h.header("X-Height").c_str(),sha.c_str(),limit)){h.end();return false;}
 String dw=h.header("X-Width"),dh=h.header("X-Height"),de=h.header("X-RIO-Session"),dt=h.header("X-Task-ID"),da=h.header("X-Attachment-ID"),dp=h.header("X-Page"),dps=h.header("X-Pages"),dz=h.header("X-Zoom"),dx=h.header("X-Tile-X"),dy=h.header("X-Tile-Y");
 int length=h.getSize();if(length>int(limit)||length==0){h.end();return false;}
 BoundedStream sink(response,limit,chat);
 int result=h.writeToStream(&sink);h.end();
 if(read_timeout&&result==HTTPC_ERROR_READ_TIMEOUT)*read_timeout=true;
 if(!chat_current(chat)||result<=0||sink.overflow||size_t(result)!=sink.used||(length>=0&&size_t(length)!=sink.used))return false;
 if(binary){
    if(sink.used!=(document?limit:51200))return false;uint8_t hash[32];char hex[65];
    if(mbedtls_sha256((const unsigned char*)response,sink.used,hash,0)!=0)return false;
    for(unsigned i=0;i<32;i++)snprintf(hex+2*i,3,"%02x",hash[i]);
    if(sha!=hex)return false;
    if(document){rio_doc_wire::FrameHeaders f{de.c_str(),dt.c_str(),da.c_str(),dp.c_str(),dps.c_str(),dz.c_str(),dx.c_str(),dy.c_str(),dw.c_str(),dh.c_str(),sha.c_str()};if(!rio_doc_wire::frame(*document,f,epoch,sink.used,true))return false;}
 }
 bytes=sink.used;return true;
}
bool push(const Result& r){
 // Never block UI; if result queue overflows, invalidate all in-flight identity.
 if(xQueueSend(results,&r,0)!=pdPASS){next_generation(false);xQueueReset(results);reset_events();Result loss{};loss.type=Result::Lost;loss.generation=generation.load();xQueueSend(results,&loss,0);return false;}return true;
}

size_t json_escape(const char* src,char* dst,size_t cap){
 size_t n=0;for(const unsigned char* p=reinterpret_cast<const unsigned char*>(src);*p;++p){
  char tmp[2];size_t len=0;
  if(*p=='"'||*p=='\\'){tmp[0]='\\';tmp[1]=char(*p);len=2;}
  else if(*p=='\n'||*p=='\r'||*p=='\t'){tmp[0]='\\';tmp[1]=*p=='\n'?'n':*p=='\r'?'r':'t';len=2;}
  else if(*p<0x20||*p==0x7f)continue;else{tmp[0]=char(*p);len=1;}
  if(n+len+1>=cap)return 0;memcpy(dst+n,tmp,len);n+=len;
 }dst[n]=0;return n;
}
void run_chat_job(const ChatJob& j){
 if(!chat_current(&j))return;
 // Keep both the bounded PSRAM reply and the decoder's ~16KiB tokens off
 // the 12KiB FreeRTOS stack.
 std::unique_ptr<char[]> body(new(std::nothrow) char[1400]);
 char* reply=(char*)heap_caps_malloc(rio_wire::MAX_BODY,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 ChatReply r{};r.local=j.local;r.remote=j.remote;r.turn=j.turn;r.generation=j.generation;
 if(body&&reply){
  char esc[1050],rid[80];
  const uint32_t origin=j.action_id&&j.action_origin?j.action_origin:j.local;
  if(j.action_id)snprintf(rid,sizeof rid,"mcu-schedule-%08lx-%08lx-%08lx",(unsigned long)request_tag,(unsigned long)origin,(unsigned long)j.action_id);
  else chat_request_id(j.local,j.turn,rid);
  size_t n=json_escape(j.text,esc,sizeof esc);
  int need=n?snprintf(body.get(),1400,"{\"request_id\":\"%s\",\"session_epoch\":%lu,\"conversation_id\":\"watch-%08lx-%08lx\",\"message\":\"%s\"}",rid,(unsigned long)j.remote,(unsigned long)request_tag,(unsigned long)origin,esc):0;
  size_t got=0;int status=0;
  bool attempted=false;
  bool sent=need>0&&need<1400&&http(j.profile?(!strncmp(j.text,"action\n",7)?rio_gateway_routes::watch_action:rio_gateway_routes::watch_profile):rio_gateway_routes::plan,body.get(),reply,got,status,j.remote,rio_wire::MAX_BODY,false,nullptr,24000,true,&j,&attempted);
  char err[48]{};
  auto parser=sent?make_parser(reply,got):ParserPtr{};
  bool parsed=parser&&parser->chat_reply(r.ok,r.text,sizeof r.text,err,sizeof err,r.status,sizeof r.status)&&(!r.ok||status==200);
  const char* unavailable=!j.profile&&attempted?"Plan outcome unconfirmed; check Tasks or schedules":"Model unavailable";
  if(!parsed){r.ok=false;strcpy(r.status,unavailable);}
  else if(!r.ok){
    if(!strcmp(err,"provider_offline"))strcpy(r.status,"Model not configured");
    else if(!strcmp(err,"conversation_busy"))strcpy(r.status,"Previous request still finishing");
    else strcpy(r.status,unavailable);
  }else if(!r.status[0])strcpy(r.status,"RIO");
 }else{r.ok=false;strcpy(r.status,"Gateway memory busy");}
 heap_caps_free(reply);
 if(chat_current(&j)){xQueueOverwrite(chat_replies,&r);wake_gateway();}
}
void run_image_job(const Event& e){
 if(!live.load()||e.generation!=generation.load()||!e.remote||!e.parent||!e.task)return;
 // Reserve the small receipt slot at gateway start. A failed large PSRAM
 // allocation can therefore report an immediate scoped error without
 // requiring another allocation or losing the mandatory task connection.
 Preview p{e.generation,e.remote,e.local,e.parent,e.task,e.nonce,false,nullptr};
 p.pixels=(uint8_t*)heap_caps_malloc(PREVIEW_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(p.pixels){
   char path[128];snprintf(path,sizeof(path),"%s%lu%s%lu%s",rio_gateway_routes::task_prefix,(unsigned long)e.parent,rio_gateway_routes::attachments_segment,(unsigned long)e.task,rio_gateway_routes::preview_suffix);
   size_t got=0;int code=0;p.ok=http(path,nullptr,(char*)p.pixels,got,code,e.remote,PREVIEW_BYTES,true);
   if(!p.ok){heap_caps_free(p.pixels);p.pixels=nullptr;}
 }
 if(live.load()&&e.generation==generation.load())publish_preview(p);else heap_caps_free(p.pixels);
}
void run_doc_job(const Event& e){
 if(!live.load()||e.generation!=generation.load())return;
 auto* d=(DocReply*)heap_caps_calloc(1,sizeof(DocReply),MALLOC_CAP_8BIT);
 if(!d)return;
 d->generation=e.generation;d->remote=e.remote;d->info.request=e.document;
 char path[192],json[180],key[81]; // request_path accepts up to 80 bytes plus NUL.
 snprintf(key,sizeof key,"mcu-doc-%08lx-%08lx-%08lx",(unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.document.nonce);
 if(rio_doc_wire::request_path(e.document,key,path,sizeof path,json,sizeof json)){
  size_t got=0;int code=0;
  if(e.document.op==RIO_DOC_PAGE){
   size_t n=uint32_t(e.document.size)*e.document.size*2;
   d->pixels=(uint8_t*)heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
   d->info.ok=d->pixels&&http(path,nullptr,(char*)d->pixels,got,code,e.remote,n,true,&d->info);
  }else{
   // The control worker retains its mandatory snapshot buffer. Allocate a
   // separate bounded buffer only for this document metadata request.
   auto* buf=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
   if(!buf)buf=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_8BIT);
   d->info.ok=buf&&http(path,json[0]?json:nullptr,buf,got,code,e.remote,rio_wire::TASK_BODY,false,&d->info)&&rio_doc_wire::decode(d->info,buf,got,e.remote);
   heap_caps_free(buf);
  }
 }
 if(live.load()&&e.generation==generation.load())publish_doc(d);else free_doc(d);
}
void chat_worker(void*){
 // Long model and document requests are separate from polling, approvals
 // and task controls. Reuse this worker/stack rather than adding a third
 // TLS worker to the ESP32-S3. Chat remains preferred when both are queued.
 while(live.load()){
   ChatJob j{};if(xQueueReceive(chatq,&j,pdMS_TO_TICKS(100))==pdPASS){run_chat_job(j);continue;}
   Event e{};if(xQueueReceive(doc_events,&e,0)==pdPASS){if(e.action==RIO_ACT_OPEN_ATTACHMENT)run_image_job(e);else run_doc_job(e);continue;}
   if(uxQueueMessagesWaiting(control_events)==0&&!control_inflight.load()&&xQueueReceive(weather_events,&e,0)==pdPASS&&live.load()&&e.generation==generation.load()){
      // Weather metadata refresh does not share the task-control snapshot buffer.
      auto* buf=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
      if(!buf)buf=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_8BIT);
      if(buf){size_t got=0;int code=0;(void)http(rio_gateway_routes::weather_refresh,"{}",buf,got,code,e.remote);heap_caps_free(buf);}
   }
 }
 chat_worker_running.store(false);vTaskDelete(nullptr);
}
void cancel_plans(uint32_t epoch,char* body){
 CancelJob c{};
 // Retries are bounded; never spin on an unavailable gateway. An old
 // request can only be cancelled if the remote session is still identical.
 for(unsigned i=0;i<8&&live.load()&&xQueueReceive(cancelq,&c,0)==pdPASS;++i){
   if(c.remote!=epoch)continue;
   char json[192];int n=snprintf(json,sizeof json,"{\"request_id\":\"%s\",\"session_epoch\":%lu}",c.rid,(unsigned long)c.remote);
   size_t got=0;int code=0;
   if(n>0&&size_t(n)<sizeof json&&!http(rio_gateway_routes::plan_cancel,json,body,got,code,c.remote,rio_wire::TASK_BODY,false,nullptr,3000)){
      if(++c.tries<2)(void)xQueueSend(cancelq,&c,0);break;
   }
 }
}
void worker(void* context){
 // The mandatory snapshot buffer was reserved before the worker started.
 // Free it explicitly before vTaskDelete: MCU task deletion does not unwind
 // the C++ stack, so a local unique_ptr alone would leak on every stop.
 char* body=static_cast<char*>(context);
 char* service_body=nullptr;
 rio_wire::IdMap* map=nullptr;
 uint32_t service_generation=0,watch_seq=0,last_service=0;
 // Parser uses bounded token storage on heap, not the task's small stack.
 uint32_t last_wifi=0,epoch=0,seq=0,last_active=0,transport_epoch=0;bool online=false,had_activity=false;
 uint32_t retry_ms=900;
 if(body){
    WiFi.persistent(false);WiFi.mode(WIFI_STA);
#ifdef ARDUINO_ARCH_ESP32
    WiFi.setSleep(true);
#endif
    WiFi.begin(cfg.ssid,cfg.password);last_wifi=millis();
    while(live.load()){
      if(WiFi.status()!=WL_CONNECTED){retry_ms=900;manual_retry.store(false);if(online){transport_epoch=epoch;online=false;epoch=seq=0;Result r{};r.type=Result::Lost;r.generation=next_generation(true);if(!push(r))transport_epoch=0;reset_events();}
         if(millis()-last_wifi>=10000){WiFi.begin(cfg.ssid,cfg.password);last_wifi=millis();}
         vTaskDelay(pdMS_TO_TICKS(200));continue;}
      if(time(nullptr)<1704067200){retry_ms=900;manual_retry.store(false);if(online||transport_epoch){transport_epoch=0;online=false;epoch=seq=0;Result r{};r.type=Result::Lost;r.generation=next_generation(false);push(r);reset_events();}vTaskDelay(pdMS_TO_TICKS(500));continue;}
      if(online)cancel_plans(epoch,body);
      // Owner task/approval controls get reserved capacity and priority over
      // auxiliary requests. Bound each burst so snapshots cannot be starved
      // by continued UI navigation or repeated media/weather refreshes.
      Event e{};bool priority=false;for(unsigned processed=0;processed<8&&live.load()&&take_control_or_event(e,priority);++processed){
         ControlFlight flight{priority};
         if(online)cancel_plans(epoch,body);
         if(e.action==RIO_ACT_APP_ACTION&&e.task==((uint32_t(RIO_APP_WEATHER)<<16)|1)){
           if(online&&e.remote==epoch&&e.generation==generation.load()){
             // Preserve control priority, then forward bounded ordinary
             // refresh work to the existing chat/document worker.
             (void)xQueueSend(weather_events,&e,0);
           }
           continue;
         }
         if(e.action==RIO_ACT_PHONE_ANSWER||e.action==RIO_ACT_PHONE_HANGUP){
            if(online&&e.remote==epoch&&e.generation==generation.load()&&rio_phone_target_valid(e.key)){
              char json[256];int n=snprintf(json,sizeof(json),"{\"request_id\":\"mcu-phone-%08lx-%08lx-%08lx\",\"action\":\"%s\",\"target_id\":\"%s\",\"value\":null}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,e.action==RIO_ACT_PHONE_ANSWER?"call.answer":"call.hangup",e.key);
              size_t got=0;int code=0;if(n>0&&size_t(n)<sizeof(json))(void)http(rio_gateway_routes::phone_request,json,body,got,code,e.remote);
            }
            continue;
         }
         if(e.action==RIO_ACT_NOTIFICATION_READ||e.action==RIO_ACT_TRACK_SELECT||e.action==RIO_ACT_PLAY_PAUSE||
             e.action==RIO_ACT_TRACK_NEXT||e.action==RIO_ACT_TRACK_PREV||e.action==RIO_ACT_VOLUME_UP||e.action==RIO_ACT_VOLUME_DOWN){
            if(online&&e.remote==epoch&&e.generation==generation.load()){
              char json[180];const char* path=rio_gateway_routes::music_control;
              if(e.action==RIO_ACT_NOTIFICATION_READ){path=rio_gateway_routes::notification_read;snprintf(json,sizeof(json),"{\"id\":\"%s\"}",e.key);}
              else if(e.action==RIO_ACT_TRACK_SELECT)snprintf(json,sizeof(json),"{\"action\":\"select\",\"id\":\"%s\"}",e.key);
              else if(e.action==RIO_ACT_VOLUME_UP||e.action==RIO_ACT_VOLUME_DOWN)snprintf(json,sizeof(json),"{\"action\":\"volume\",\"volume\":%u}",e.volume);
              else snprintf(json,sizeof(json),"{\"action\":\"%s\"}",e.action==RIO_ACT_TRACK_NEXT?"next":e.action==RIO_ACT_TRACK_PREV?"previous":e.playing?"pause":e.paused?"resume":"play");
              size_t got=0;int code=0;(void)http(path,json,body,got,code,e.remote);
            }
            continue;
         }
         Result r{};r.type=Result::Ack;r.generation=generation.load();r.event=e;r.accepted=false;
         if(online&&e.remote==epoch&&e.generation==generation.load()){
            char json[384],path[96];
            if(e.approval){
              snprintf(path,sizeof(path),"%s%lu%s",rio_gateway_routes::proposal_prefix,(unsigned long)e.task,rio_gateway_routes::decision_suffix);
              snprintf(json,sizeof(json),"{\"request_id\":\"mcu-ap-%08lx-%08lx-%08lx\",\"session_epoch\":%lu,\"digest\":\"%s\",\"decision\":\"%s\"}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,(unsigned long)e.remote,e.digest,e.resume?"approve":"reject");
            }else{
              strcpy(path,rio_gateway_routes::actions);
              snprintf(json,sizeof(json),"{\"request_id\":\"mcu-%08lx-%08lx-%08lx\",\"session_epoch\":%lu,\"task_id\":%lu,\"action\":\"%s\"}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,(unsigned long)e.remote,(unsigned long)e.task,e.resume?"resume":"cancel");
            }
            size_t size=0;int status=0;bool rejected=false;
            if(http(path,json,body,size,status,0,rio_wire::TASK_BODY,false,nullptr,0,!e.approval)){
               auto p=make_parser(body,size);
               if(e.approval)r.accepted=p&&p->approval_ack(e.task,e.remote,e.digest,e.resume);
               else if(status==200)r.accepted=p&&p->ack(e.task);
               else if(status>=400&&status<500)rejected=p&&p->task_rejected();
            }
            r.unconfirmed=!e.approval&&!r.accepted&&!rejected;
         }
         if(live.load()&&!push(r)){online=false;epoch=seq=0;}
      }
      size_t size=0;int status=0;bool read_timeout=false;bool ok=http(rio_gateway_routes::snapshot,nullptr,body,size,status,0,rio_wire::TASK_BODY,false,nullptr,0,false,nullptr,nullptr,&read_timeout);
      rio_wire::Snap snap{};
      if(ok){auto p=make_parser(body,size);ok=p&&p->snapshot(snap);}
      if(!ok||(online&&snap.epoch==epoch&&snap.seq<seq)){
         // Known Wi-Fi loss or an explicit HTTP *read* timeout is transport
         // interruption, not an HTTP rejection, TLS/clock or protocol failure.
         // Preserve only bounded generic cue/retry metadata for the same
         // authenticated remote; repeated timeouts cannot rebind authority.
          // A complete HTTP response (including a rejected status or a
          // malformed 200 snapshot) is authoritative failure even if Wi-Fi
          // drops before this branch. Preserve the same-remote replay fence
          // only for a known read timeout or a transport failure with no
          // HTTP response at all.
          const bool got_http_response=status>=100&&status<600;
          if(read_timeout||(!got_http_response&&WiFi.status()!=WL_CONNECTED)){
           if(online){transport_epoch=epoch;online=false;epoch=seq=0;Result r{};r.type=Result::Lost;r.generation=next_generation(true);if(!push(r))transport_epoch=0;reset_events();}
         }else if(online||transport_epoch){transport_epoch=0;online=false;epoch=seq=0;Result r{};r.type=Result::Lost;r.generation=next_generation(false);push(r);reset_events();}
      }else if(!online||snap.epoch!=epoch||snap.seq>seq){
         if(!online||snap.epoch!=epoch){next_generation(!online&&transport_epoch&&transport_epoch==snap.epoch);reset_events();}
         transport_epoch=0;online=true;epoch=snap.epoch;seq=snap.seq;Result r{};r.type=Result::Snap;r.generation=generation.load();r.snap=snap;if(!push(r)){online=false;epoch=seq=0;}
      }
      // Revoke immediately above on an invalid snapshot. Once disconnected,
      // bound retry frequency even when an old UI/cancel signal wakes the queue.
      // A healthy authenticated snapshot restores the original fast cadence.
      if(!online){
         const uint32_t started=millis();
         while(live.load()&&WiFi.status()==WL_CONNECTED){
            uint32_t elapsed=uint32_t(millis()-started);if(elapsed>=retry_ms||(elapsed>=900&&manual_retry.exchange(false)))break;
            // A manual request arriving before the minimum retry interval must
            // wake at that minimum, not sleep the remaining exponential backoff.
            uint32_t wait_ms=retry_ms-elapsed;if(manual_retry.load()&&elapsed<900)wait_ms=std::min<uint32_t>(wait_ms,900-elapsed);
            wait_gateway(wait_ms);
         }
         retry_ms=retry_ms<2000?retry_ms*2:4000;
         continue;
      }
      retry_ms=900;manual_retry.store(false);
      bool active=snap.has_proposal||chat_active_turn.load()!=0;
      if(online)for(unsigned i=0;i<snap.count;++i)active|=snap.tasks[i].can_stop;
      // Short burst bridges the gap between a completed step and the next
      // review being published, even when the prior task is already terminal.
      if(active){had_activity=true;last_active=millis();}
      active|=had_activity&&uint32_t(millis()-last_active)<2000;
      if(online&&live.load()&&(service_generation!=generation.load()||uint32_t(millis()-last_service)>=1200)
          &&uxQueueMessagesWaiting(control_events)==0&&uxQueueMessagesWaiting(events)==0&&uxQueueMessagesWaiting(cancelq)==0){
         last_service=millis();uint32_t current=generation.load();
         if(service_generation!=current){if(map)memset(map,0,sizeof(*map));service_generation=current;watch_seq=0;}
         // Optional Watch services must recover if PSRAM is temporarily busy
         // at startup. Retry at the normal, bounded service polling cadence,
         // without restarting the authenticated task link or spinning.
         if(!service_body)service_body=(char*)heap_caps_malloc(rio_wire::MAX_BODY,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
         if(!map)map=(rio_wire::IdMap*)heap_caps_calloc(1,sizeof(rio_wire::IdMap),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
         auto* r=service_body&&map?(Services*)heap_caps_calloc(1,sizeof(Services),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT):nullptr;
         if(r&&watch_seq<UINT32_MAX){
            r->generation=current;r->epoch=epoch;r->seq=++watch_seq;
            r->value.model.music_position_ms=-1;r->value.model.music_volume=255;
            size_t got=0;int code=0;uint32_t started=millis();
            if(http(rio_gateway_routes::watch_snapshot,nullptr,service_body,got,code,epoch,rio_wire::MAX_BODY,false,nullptr,1500)){
                 auto p=make_parser(service_body,got);
                 if(!p||!p->watch(r->value,*map)){memset(&r->value,0,sizeof(r->value));r->value.model.music_position_ms=-1;r->value.model.music_volume=255;}else{r->value.model.agent.gateway_latency_ms=uint32_t(millis()-started);r->value.model.agent.latency_valid=true;}
            }
            if(live.load()&&current==generation.load())publish(watches,r);else heap_caps_free(r);
         }else if(r)heap_caps_free(r);
      }
      // Active tasks are refreshed promptly; idle uses fewer TLS handshakes.
      // Input or chat completion wakes either wait without waiting for a timer.
      wait_gateway(active?200:900);
    }
 }
 heap_caps_free(service_body);heap_caps_free(map);heap_caps_free(body);
 // The chat worker may still be unwinding a bounded TLS operation.
 live.store(false);chat_active_turn.store(0);
 while(chat_worker_running.load())vTaskDelay(pdMS_TO_TICKS(20));
 // Final drain after both producers stop also catches a result that raced
 // the UI's early shutdown drain.
 drain_docs();drain_previews();drain<Services>(watches);
 WiFi.disconnect(false,false);
 memset(&cfg,0,sizeof(cfg));worker_running.store(false);vTaskDelete(nullptr);
}
void unlink_ui(bool preserve=false){
 stop_chat();
 if(remote_epoch){
   if(voice_hook)voice_hook(0,local_epoch,remote_epoch,rio_app_conversation_id(),true,voice_ctx);
   if(preserve){retained_remote_epoch=remote_epoch;rio_app_set_service_session_transport(nullptr,nullptr,false,local_epoch);}
   else rio_app_set_service_session(nullptr,nullptr,false,local_epoch);
   remote_epoch=applied_seq=0;
 }
 if(!preserve){retained_remote_epoch=0;rio_app_clear_offline_cues();}
 proposal_id=0;proposal_digest[0]=0;approval_nonce=0;visible_count=0;service_seq=0;music_paused=false;
}
void hook(RioAction action,uint32_t id,void*){
 if(action==RIO_ACT_DOCUMENT_REQUEST){
    RioDocRequest q{};if(!rio_documents_pending(local_epoch,id,&q))return;Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.action=action;e.document=q;
    if(!remote_epoch||!live.load()||seen_generation!=generation.load()||!doc_events||xQueueOverwrite(doc_events,&e)!=pdPASS)rio_documents_error(&q,"Watch link busy");return;
 }
 if(action==RIO_ACT_OPEN_ATTACHMENT){
    auto* model=rio_app_model();Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.task=id;e.parent=model->selected_task;e.action=action;
    e.nonce=rio_app_preview_request_id();if(!e.parent||!id||!e.nonce)return;
    if(!remote_epoch||!live.load()||seen_generation!=generation.load()||!doc_events||xQueueOverwrite(doc_events,&e)!=pdPASS)rio_app_preview_failed(local_epoch,e.parent,id,e.nonce);return;
 }
 if(action==RIO_ACT_CHAT_SEND){
    uint32_t turn=0;if(!rio_app_chat_started_scoped(local_epoch,&turn)){rio_app_chat_abort_scoped(local_epoch,"Gateway link busy");return;}
    ChatJob cj{local_epoch,generation.load(),remote_epoch,turn,{}};cj.profile=id==1;cj.action_id=rio_app_model()->profile_action_request_id;cj.action_origin=rio_app_model()->profile_action_origin_epoch;strncpy(cj.text,rio_app_model()->chat_outgoing,sizeof cj.text-1);cj.text[sizeof cj.text-1]=0;
    if(!remote_epoch||!live.load()||seen_generation!=generation.load()||!chatq){
      rio_app_chat_abort_scoped(local_epoch,"Gateway link busy");return;
    }
    chat_active_turn.store(turn);
    if(xQueueSend(chatq,&cj,0)!=pdPASS){chat_active_turn.store(0);rio_app_chat_abort_scoped(local_epoch,"Gateway link busy");}
    return;
 }
 if(action==RIO_ACT_STOP&&!id&&rio_app_model()->chat_busy){stop_chat();return;}
 if(action==RIO_ACT_TALK_START||action==RIO_ACT_TALK_END||(action==RIO_ACT_STOP&&!id)){
    const uint32_t conversation=rio_app_conversation_id();
    if(voice_hook&&remote_epoch&&seen_generation==generation.load()&&live.load()&&voice_hook((int)action,local_epoch,remote_epoch,conversation,false,voice_ctx))return;
    if(conversation)rio_app_end_conversation_scoped(local_epoch,conversation);
    if(remote_epoch)rio_app_feedback_scoped(local_epoch,RIO_IDLE,"Voice unavailable","",false);
    return;
 }
 if(action==RIO_ACT_CONTINUE||action==RIO_ACT_STOP){
    uint32_t nonce=rio_app_pending_request_id(id);
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.task=id;e.nonce=nonce;e.generation=seen_generation;e.resume=action==RIO_ACT_CONTINUE;
    if(!remote_epoch||!nonce||seen_generation!=generation.load()||!live.load()||enqueue_event(e,true)!=pdPASS)rio_app_task_action_result(local_epoch,id,nonce,false);
 }else if(action==RIO_ACT_APPROVE||action==RIO_ACT_REJECT){
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.task=id;e.generation=seen_generation;
    e.approval=true;e.resume=action==RIO_ACT_APPROVE;
    if(approval_nonce==UINT32_MAX||!remote_epoch||id!=proposal_id||!proposal_digest[0]||seen_generation!=generation.load()||!live.load()){
       rio_app_approval_result(local_epoch,id,false);return;
    }
    e.nonce=++approval_nonce;memcpy(e.digest,proposal_digest,sizeof(e.digest));
    if(enqueue_event(e,true)!=pdPASS)rio_app_approval_result(local_epoch,id,false);
 }else if(action==RIO_ACT_APP_ACTION&&id==((uint32_t(RIO_APP_WEATHER)<<16)|1)){
    if(!remote_epoch||!live.load()||seen_generation!=generation.load())return;
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.task=id;e.action=action;
    (void)enqueue_event(e);
 }else if(action==RIO_ACT_PHONE_ANSWER||action==RIO_ACT_PHONE_HANGUP){
    if(!remote_epoch||!live.load()||seen_generation!=generation.load()||phone_nonce==UINT32_MAX)return;
    auto* model=rio_app_model();const auto& p=model->watch_services.phone;
    if(id!=model->watch_services_seq||!(action==RIO_ACT_PHONE_ANSWER?rio_phone_can_answer(&p):rio_phone_can_hangup(&p)))return;
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.action=action;e.nonce=++phone_nonce;
    if(!copy(e.key,p.target_id)||enqueue_event(e,true)!=pdPASS)rio_app_feedback_scoped(local_epoch,RIO_IDLE,"Watch link busy","",false);
 }else if(action==RIO_ACT_NOTIFICATION_READ||action==RIO_ACT_TRACK_SELECT||
    action==RIO_ACT_PLAY_PAUSE||action==RIO_ACT_TRACK_NEXT||action==RIO_ACT_TRACK_PREV||action==RIO_ACT_VOLUME_UP||action==RIO_ACT_VOLUME_DOWN){
    if(!remote_epoch||!live.load()||seen_generation!=generation.load())return;
    auto* model=rio_app_model();Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.task=id;e.action=action;
    {
      if(action==RIO_ACT_NOTIFICATION_READ||action==RIO_ACT_TRACK_SELECT){
        bool found=false;for(unsigned i=0;i<visible_count;i++)if(visible[i].id==id&&visible[i].track==(action==RIO_ACT_TRACK_SELECT)){memcpy(e.key,visible[i].key,sizeof(e.key));found=true;break;}if(!found)return;
      }else if(model->page!=RIO_MUSIC||model->watch_services.music_status!=RIO_DATA_AVAILABLE)return;
      e.playing=model->watch_services.music_playing;e.paused=music_paused;e.volume=id<=100?id:0;
    }
    if(enqueue_event(e)!=pdPASS)rio_app_feedback_scoped(local_epoch,RIO_IDLE,"Watch link busy","",false);
 }else if(remote_epoch){
    uint32_t conversation=rio_app_conversation_id();
    if(conversation)rio_app_end_conversation_scoped(local_epoch,conversation);
    rio_app_feedback_scoped(local_epoch,RIO_IDLE,"Not supported by MCU link","",false);
 }
}
}
void rio_esp_gateway_bind_voice(RioEspVoiceHook hook,void* ctx){voice_hook=hook;voice_ctx=ctx;}
bool rio_esp_gateway_cancel_plan(uint32_t remote,const char* rid){return queue_cancel(remote,rid);}
void rio_esp_gateway_refresh(){if(live.load())wake_gateway();}
bool rio_esp_gateway_start(const RioEspGatewayConfig& input){
 if(worker_running.load()||chat_worker_running.load()||running||rio_app_model()->demo)return false;
 Config pending{};
 if(!copy(pending.ssid,input.ssid)||!*pending.ssid||!copy(pending.password,input.password)||!copy(pending.origin,input.https_origin)||!valid_origin(pending.origin)
   ||!copy(pending.ca,input.ca_pem)||!strstr(pending.ca,"-----BEGIN CERTIFICATE-----")||!copy(pending.token,input.bearer_token)||strlen(pending.token)<32)return false;
 for(const char* p=pending.token;*p;p++)if((unsigned char)*p<=32||(unsigned char)*p>=127)return false;
 if(!events)events=xQueueCreate(4,sizeof(Event));if(!control_events)control_events=xQueueCreate(4,sizeof(Event));if(!results)results=xQueueCreate(4,sizeof(Result));
 if(!wakeq)wakeq=xQueueCreate(1,sizeof(uint8_t));if(!wakeq)return false;
 if(!chatq)chatq=xQueueCreate(1,sizeof(ChatJob));if(!chat_replies)chat_replies=xQueueCreate(1,sizeof(ChatReply));if(!cancelq)cancelq=xQueueCreate(8,sizeof(CancelJob));if(!chatq||!chat_replies||!cancelq)return false;if(!previews)previews=xQueueCreate(1,sizeof(Preview));if(!watches)watches=xQueueCreate(1,sizeof(Services*));if(!documents)documents=xQueueCreate(1,sizeof(DocReply*));
 if(!doc_events)doc_events=xQueueCreate(1,sizeof(Event));if(!weather_events)weather_events=xQueueCreate(4,sizeof(Event));
 if(!events||!control_events||!results||!previews||!watches||!documents||!doc_events||!weather_events)return false;
 // Prefer external RAM to keep internal RAM available for TLS/task stacks.
 // A missing mandatory response buffer is a synchronous startup failure,
 // rather than an apparently started worker that silently exits offline.
 auto* body=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!body)body=(char*)heap_caps_malloc(rio_wire::TASK_BODY,MALLOC_CAP_8BIT);
 if(!body)return false;
 drain_docs();
 drain_previews();drain<Services>(watches);
 xQueueReset(wakeq);xQueueReset(doc_events);reset_events();xQueueReset(results);xQueueReset(chatq);xQueueReset(chat_replies);xQueueReset(cancelq);chat_active_turn.store(0);cfg=pending;memset(&pending,0,sizeof(pending));
 request_tag=esp_random();control_inflight.store(false);live.store(true);worker_running.store(true);chat_worker_running.store(true);seen_generation=next_generation(false);running=true;
 if(xTaskCreatePinnedToCore(worker,"rio-https",12288,body,2,nullptr,0)!=pdPASS){heap_caps_free(body);live.store(false);worker_running.store(false);chat_worker_running.store(false);running=false;memset(&cfg,0,sizeof(cfg));return false;}
 if(xTaskCreatePinnedToCore(chat_worker,"rio-chat",12288,nullptr,2,nullptr,0)!=pdPASS){live.store(false);chat_worker_running.store(false);running=false;return false;}
 return true;
}
void rio_esp_gateway_poll(){
 if(!running)return;
 if(rio_app_take_reconnect_request()){manual_retry.store(true);wake_gateway();}
 const uint32_t current=generation.load();
 if(current!=seen_generation){unlink_ui(current==transport_generation.load());seen_generation=current;}
 Result r{};
 while(xQueueReceive(results,&r,0)==pdPASS){
    if(r.generation!=generation.load())continue;
    // A reconnect can occur between the first generation load above and
    // receiving its snapshot. Retire the old UI link before applying it,
    // even when the same remote epoch returns after a Wi-Fi interruption.
    if(r.generation!=seen_generation){unlink_ui(r.generation==transport_generation.load());seen_generation=r.generation;if(r.generation!=generation.load())continue;}
    if(r.type==Result::Lost){unlink_ui(r.generation==transport_generation.load());continue;}
    if(r.type==Result::Ack){if(r.event.local==local_epoch&&r.event.remote==remote_epoch){if(r.event.approval){if(r.event.task==proposal_id&&!strcmp(r.event.digest,proposal_digest))rio_app_approval_result(local_epoch,r.event.task,r.accepted);}else if(r.unconfirmed)rio_app_task_action_unconfirmed(local_epoch,r.event.task,r.event.nonce);else rio_app_task_action_result(local_epoch,r.event.task,r.event.nonce,r.accepted);}continue;}
    if(!remote_epoch||remote_epoch!=r.snap.epoch){
       const bool retain=r.generation==transport_generation.load()&&retained_remote_epoch==r.snap.epoch;
       unlink_ui(retain);if(local_epoch==UINT32_MAX){rio_esp_gateway_stop();return;}++local_epoch;
       if(!(retain?rio_app_set_service_session_transport(hook,nullptr,true,local_epoch):rio_app_set_service_session(hook,nullptr,true,local_epoch))){rio_esp_gateway_stop();return;}
       retained_remote_epoch=0;remote_epoch=r.snap.epoch;applied_seq=0;
    }
    if(r.snap.seq>applied_seq){
       if(!rio_app_replace_tasks_scoped(local_epoch,r.snap.seq,r.snap.tasks,r.snap.count)||!rio_app_set_attachments_scoped(local_epoch,r.snap.seq,r.snap.attachments,r.snap.attachment_count)){rio_esp_gateway_stop();return;}
       applied_seq=r.snap.seq;
       if(!r.snap.has_proposal){
          if(proposal_id)rio_app_revoke_approval_scoped(local_epoch,proposal_id);
          proposal_id=0;proposal_digest[0]=0;
       }else if(proposal_id!=r.snap.proposal.id){
          if(proposal_id)rio_app_revoke_approval_scoped(local_epoch,proposal_id);
          if(rio_app_set_approval_scoped(local_epoch,&r.snap.proposal)){
             proposal_id=r.snap.proposal.id;memcpy(proposal_digest,r.snap.digest,sizeof(proposal_digest));
          }else{rio_esp_gateway_stop();return;}
       }else if(strcmp(r.snap.digest,proposal_digest)){rio_esp_gateway_stop();return;}
    }
 }
 ChatReply reply{};
 if(xQueueReceive(chat_replies,&reply,0)==pdPASS&&reply.generation==generation.load()&&reply.local==local_epoch&&reply.remote==remote_epoch&&reply.turn==chat_active_turn.load()){
    chat_active_turn.store(0);rio_app_chat_reply_scoped(local_epoch,reply.turn,reply.ok,reply.text,reply.status);
 }
 Services* w=nullptr;if(xQueueReceive(watches,&w,0)==pdPASS){
   if(w&&w->generation==generation.load()&&w->epoch==remote_epoch&&w->seq>service_seq){
      if(rio_app_set_watch_services_scoped(local_epoch,w->seq,&w->value.model)){
          service_seq=w->seq;visible_count=w->value.count;memcpy(visible,w->value.visible,sizeof(visible));music_paused=w->value.paused;
      }else {
          memset(&w->value.model,0,sizeof(w->value.model));w->value.model.music_position_ms=-1;w->value.model.music_volume=255;
          rio_app_set_watch_services_scoped(local_epoch,w->seq,&w->value.model);visible_count=0;music_paused=false;service_seq=w->seq;
      }
   }heap_caps_free(w);
 }
 DocReply* document=nullptr;if(xQueueReceive(documents,&document,0)==pdPASS){if(document&&document->generation==generation.load()&&document->remote==remote_epoch&&document->info.request.epoch==local_epoch)rio_doc_wire::apply(document->info,document->pixels);free_doc(document);}
 Preview preview{};if(xQueueReceive(previews,&preview,0)==pdPASS){
    if(preview.generation==generation.load()&&preview.remote==remote_epoch&&preview.local==local_epoch){
       if(preview.ok&&preview.pixels)rio_app_set_preview_rgb565(local_epoch,preview.task,preview.id,preview.nonce,160,160,preview.pixels,PREVIEW_BYTES);
       else rio_app_preview_failed(local_epoch,preview.task,preview.id,preview.nonce);
    }
    heap_caps_free(preview.pixels);
 }
}
void rio_esp_gateway_stop(){live.store(false);wake_gateway();running=false;unlink_ui();reset_events();if(results)xQueueReset(results);if(chatq)xQueueReset(chatq);if(doc_events)xQueueReset(doc_events);drain_docs();drain_previews();drain<Services>(watches);}

bool rio_esp_gateway_worker_active(){return worker_running.load()||chat_worker_running.load();}
