#include "rio_esp_gateway.h"
#include "rio_wire.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <atomic>
#include <memory>
#include <time.h>
#include <ctype.h>
namespace {
struct Config {char ssid[33],password[65],origin[160],ca[4096],token[257];};
struct Event {uint32_t remote,local,task,nonce,generation;bool resume,approval;char digest[65];};
struct Result {enum Type:uint8_t{Lost,Snap,Ack} type;uint32_t generation;rio_wire::Snap snap;Event event;bool accepted;};
Config cfg{};
QueueHandle_t events=nullptr,results=nullptr;
std::atomic<bool> live{false},worker_running{false};
std::atomic<uint32_t> generation{0};
uint32_t local_epoch=0,remote_epoch=0,applied_seq=0,seen_generation=0;
uint32_t request_tag=0,proposal_id=0,approval_nonce=0;char proposal_digest[65]{};
bool running=false;
template<size_t N> bool copy(char(&dst)[N],const char* src){if(!src)return false;size_t n=strnlen(src,N);if(n>=N)return false;memcpy(dst,src,n+1);return true;}
bool valid_origin(const char* u){
 if(strncmp(u,"https://",8))return false;const char* p=u+8;const char* first=p;
 for(;*p&&*p!=':';++p){if(!isalnum((unsigned char)*p)&&*p!='.'&&*p!='-')return false;}
 if(p==first||p[-1]=='.'||p[-1]=='-')return false;
 if(*p==':'){++p;unsigned port=0;if(!*p)return false;for(;*p;p++){if(!isdigit((unsigned char)*p)||port>6553)return false;port=port*10+(*p-'0');}if(!port||port>65535)return false;}
 return !*p;
}
class BoundedStream:public Stream {
 char* buffer;size_t maxlen;
public:
 size_t used=0;bool overflow=false;
 BoundedStream(char* p,size_t n):buffer(p),maxlen(n){}
 size_t write(uint8_t v)override{return write(&v,1);}
 size_t write(const uint8_t* data,size_t n)override{if(n>maxlen-used){overflow=true;return 0;}memcpy(buffer+used,data,n);used+=n;return n;}
 int available()override{return 0;}int read()override{return -1;}int peek()override{return -1;}void flush()override{}
};
bool http(const char* path,const char* body,char* response,size_t& bytes,int& status){
 if(!live.load()||WiFi.status()!=WL_CONNECTED||time(nullptr)<1704067200)return false;
 WiFiClientSecure client;client.setCACert(cfg.ca);client.setHandshakeTimeout(7);
 HTTPClient h;h.setConnectTimeout(7000);h.setTimeout(7000);h.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);h.setReuse(false);
 String url=String(cfg.origin)+path;if(!h.begin(client,url))return false;
 const char* keys[]={"Content-Type"};h.collectHeaders(keys,1);
 h.addHeader("Authorization",String("Bearer ")+cfg.token);
 if(body){h.addHeader("Content-Type","application/json");status=h.POST((uint8_t*)body,strlen(body));}
 else status=h.GET();
 if(status!=200||!h.header("Content-Type").startsWith("application/json")){h.end();return false;}
 int length=h.getSize();if(length>int(rio_wire::MAX_BODY)||length==0){h.end();return false;}
 BoundedStream sink(response,rio_wire::MAX_BODY);
 int result=h.writeToStream(&sink);h.end();
 if(result<=0||sink.overflow||size_t(result)!=sink.used||(length>=0&&size_t(length)!=sink.used))return false;
 bytes=sink.used;return true;
}
bool push(const Result& r){
 // Never block UI; if result queue overflows, invalidate all in-flight identity.
 if(xQueueSend(results,&r,0)!=pdPASS){generation.fetch_add(1);xQueueReset(results);xQueueReset(events);Result loss{};loss.type=Result::Lost;loss.generation=generation.load();xQueueSend(results,&loss,0);return false;}return true;
}
void worker(void*){
 std::unique_ptr<char[]> body(new(std::nothrow) char[rio_wire::MAX_BODY]);
 // Parser uses bounded token storage on heap, not the task's small stack.
 uint32_t last_wifi=0,epoch=0,seq=0;bool online=false;
 if(body){
    WiFi.persistent(false);WiFi.mode(WIFI_STA);WiFi.begin(cfg.ssid,cfg.password);last_wifi=millis();
    while(live.load()){
      if(WiFi.status()!=WL_CONNECTED){if(online){online=false;epoch=seq=0;generation.fetch_add(1);Result r{};r.type=Result::Lost;r.generation=generation.load();push(r);xQueueReset(events);}
         if(millis()-last_wifi>=10000){WiFi.begin(cfg.ssid,cfg.password);last_wifi=millis();}
         vTaskDelay(pdMS_TO_TICKS(200));continue;}
      if(time(nullptr)<1704067200){if(online){online=false;epoch=seq=0;generation.fetch_add(1);Result r{};r.type=Result::Lost;r.generation=generation.load();push(r);xQueueReset(events);}vTaskDelay(pdMS_TO_TICKS(500));continue;}
      Event e{};while(live.load()&&xQueueReceive(events,&e,0)==pdPASS){
         Result r{};r.type=Result::Ack;r.generation=generation.load();r.event=e;r.accepted=false;
         if(online&&e.remote==epoch&&e.generation==generation.load()){
            char json[384],path[96];
            if(e.approval){
              snprintf(path,sizeof(path),"/v1/proposals/%lu/decision",(unsigned long)e.task);
              snprintf(json,sizeof(json),"{\"request_id\":\"mcu-ap-%08lx-%08lx-%08lx\",\"session_epoch\":%lu,\"digest\":\"%s\",\"decision\":\"%s\"}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,(unsigned long)e.remote,e.digest,e.resume?"approve":"reject");
            }else{
              strcpy(path,"/v1/actions");
              snprintf(json,sizeof(json),"{\"request_id\":\"mcu-%08lx-%08lx-%08lx\",\"session_epoch\":%lu,\"task_id\":%lu,\"action\":\"%s\"}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,(unsigned long)e.remote,(unsigned long)e.task,e.resume?"resume":"cancel");
            }
            size_t size=0;int status=0;if(http(path,json,body.get(),size,status)){
               std::unique_ptr<rio_wire::Parser> p(new(std::nothrow) rio_wire::Parser(body.get(),size));
               r.accepted=p&&(e.approval?p->approval_ack(e.task,e.remote,e.digest,e.resume):p->ack(e.task));
            }
         }
         if(live.load()&&!push(r)){online=false;epoch=seq=0;}
      }
      size_t size=0;int status=0;bool ok=http("/v1/snapshot",nullptr,body.get(),size,status);
      rio_wire::Snap snap{};
      if(ok){std::unique_ptr<rio_wire::Parser> p(new(std::nothrow) rio_wire::Parser(body.get(),size));ok=p&&p->snapshot(snap);}
      if(!ok||(online&&snap.epoch==epoch&&snap.seq<seq)){
         if(online){online=false;epoch=seq=0;generation.fetch_add(1);Result r{};r.type=Result::Lost;r.generation=generation.load();push(r);xQueueReset(events);}
      }else if(!online||snap.epoch!=epoch||snap.seq>seq){
         if(!online||snap.epoch!=epoch){generation.fetch_add(1);xQueueReset(events);}
         online=true;epoch=snap.epoch;seq=snap.seq;Result r{};r.type=Result::Snap;r.generation=generation.load();r.snap=snap;if(!push(r)){online=false;epoch=seq=0;}
      }
      vTaskDelay(pdMS_TO_TICKS(600));
    }
 }
 WiFi.disconnect(false,false);
 memset(&cfg,0,sizeof(cfg));worker_running.store(false);vTaskDelete(nullptr);
}
void unlink_ui(){if(remote_epoch){rio_app_set_service_session(nullptr,nullptr,false,local_epoch);remote_epoch=applied_seq=0;}proposal_id=0;proposal_digest[0]=0;approval_nonce=0;}
void hook(RioAction action,uint32_t id,void*){
 if(action==RIO_ACT_CONTINUE||action==RIO_ACT_STOP){
    uint32_t nonce=rio_app_pending_request_id(id);
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.task=id;e.nonce=nonce;e.generation=seen_generation;e.resume=action==RIO_ACT_CONTINUE;
    if(!remote_epoch||!nonce||seen_generation!=generation.load()||!live.load()||xQueueSend(events,&e,0)!=pdPASS)rio_app_task_action_result(local_epoch,id,nonce,false);
 }else if(action==RIO_ACT_APPROVE||action==RIO_ACT_REJECT){
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.task=id;e.generation=seen_generation;
    e.approval=true;e.resume=action==RIO_ACT_APPROVE;
    if(approval_nonce==UINT32_MAX||!remote_epoch||id!=proposal_id||!proposal_digest[0]||seen_generation!=generation.load()||!live.load()){
       rio_app_approval_result(local_epoch,id,false);return;
    }
    e.nonce=++approval_nonce;memcpy(e.digest,proposal_digest,sizeof(e.digest));
    if(xQueueSend(events,&e,0)!=pdPASS)rio_app_approval_result(local_epoch,id,false);
 }else if(remote_epoch){
    uint32_t conversation=rio_app_conversation_id();
    if(conversation)rio_app_end_conversation_scoped(local_epoch,conversation);
    rio_app_feedback_scoped(local_epoch,RIO_IDLE,"Not supported by MCU link","",false);
 }
}
}
bool rio_esp_gateway_start(const RioEspGatewayConfig& input){
 if(worker_running.load()||running||rio_app_model()->demo)return false;
 Config pending{};
 if(!copy(pending.ssid,input.ssid)||!*pending.ssid||!copy(pending.password,input.password)||!copy(pending.origin,input.https_origin)||!valid_origin(pending.origin)
   ||!copy(pending.ca,input.ca_pem)||!strstr(pending.ca,"-----BEGIN CERTIFICATE-----")||!copy(pending.token,input.bearer_token)||strlen(pending.token)<32)return false;
 for(const char* p=pending.token;*p;p++)if((unsigned char)*p<=32||(unsigned char)*p>=127)return false;
 if(!events)events=xQueueCreate(4,sizeof(Event));if(!results)results=xQueueCreate(4,sizeof(Result));
 if(!events||!results)return false;
 xQueueReset(events);xQueueReset(results);cfg=pending;memset(&pending,0,sizeof(pending));
 request_tag=esp_random();live.store(true);worker_running.store(true);seen_generation=generation.fetch_add(1)+1;running=true;
 if(xTaskCreate(worker,"rio-https",12288,nullptr,1,nullptr)!=pdPASS){live.store(false);worker_running.store(false);running=false;memset(&cfg,0,sizeof(cfg));return false;}
 return true;
}
void rio_esp_gateway_poll(){
 if(!running)return;
 const uint32_t current=generation.load();
 if(current!=seen_generation){unlink_ui();seen_generation=current;}
 Result r{};
 while(xQueueReceive(results,&r,0)==pdPASS){
    if(r.generation!=generation.load())continue;
    if(r.type==Result::Lost){unlink_ui();continue;}
    if(r.type==Result::Ack){if(r.event.local==local_epoch&&r.event.remote==remote_epoch){if(r.event.approval){if(r.event.task==proposal_id&&!strcmp(r.event.digest,proposal_digest))rio_app_approval_result(local_epoch,r.event.task,r.accepted);}else rio_app_task_action_result(local_epoch,r.event.task,r.event.nonce,r.accepted);}continue;}
    if(!remote_epoch||remote_epoch!=r.snap.epoch){unlink_ui();if(local_epoch==UINT32_MAX){rio_esp_gateway_stop();return;}++local_epoch;
       if(!rio_app_set_service_session(hook,nullptr,true,local_epoch)){rio_esp_gateway_stop();return;}remote_epoch=r.snap.epoch;applied_seq=0;}
    if(r.snap.seq>applied_seq){
       if(!rio_app_replace_tasks_scoped(local_epoch,r.snap.seq,r.snap.tasks,r.snap.count)){rio_esp_gateway_stop();return;}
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
}
void rio_esp_gateway_stop(){live.store(false);running=false;unlink_ui();if(events)xQueueReset(events);if(results)xQueueReset(results);}
