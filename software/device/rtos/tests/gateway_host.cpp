// Exercises the exact MCU gateway worker code using host RTOS/TLS fixtures.
// No real Wi-Fi, ESP32 stack measurements, or model invocation.
#include "rio_esp_gateway.h"
#include "rio_wire.h"
#include "rio_doc_wire.h"
#include "rio_app.h"
#include "rio_documents.h"
#include "freertos/task.h"
#include "HTTPClient.h"
#include "WiFi.h"
#include <esp_heap_caps.h>
#include <new>
#include <cassert>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <cstdio>
#include <openssl/sha.h>

// Inject a real allocation failure in the old new[] worker path as well as
// the heap_caps path; never depend on exhausting the host's actual memory.
void* operator new[](std::size_t n,const std::nothrow_t&) noexcept {
 if(n==fixture_heap_fail_size.load())return nullptr;
 try{return ::operator new[](n);}catch(...){return nullptr;}
}
namespace {
std::thread::id owner;
RioModel model{};
RioServiceHook ui_hook=nullptr;void* ui_context=nullptr;
uint32_t ui_epoch=0,ui_turn=0,ui_seq=0;
unsigned ui_replies=0,ui_actions=0,unknown_actions=0,rejected_actions=0,transport_detaches=0,transport_rebinds=0,offline_clears=0;
std::string latest_reply,latest_status;
std::atomic<uint32_t> remote_epoch{77},snapshots{0},watch_polls{0};
std::atomic<unsigned> cancel_calls{0};
std::atomic<unsigned> document_calls{0},document_results{0},document_returned{0},image_calls{0},image_results{0},image_returned{0},image_errors{0};
std::atomic<bool> release_document{false},malformed_image{false};
bool slow_document_mode=false,slow_image_mode=false,priority_mode=false,schedule_mode=false,plan_unknown_mode=false,phone_priority_mode=false,task_receipt_mode=false,slow_weather_mode=false,slow_phone_mode=false;
std::atomic<bool> watch_blocked{false},release_watch{false},phone_entered{false},release_phone{false},release_weather{false};
std::atomic<unsigned> stop_http_calls{0},approval_http_calls{0},approval_receipts{0},weather_calls{0},weather_before_controls{0},phone_http_calls{0},weather_before_phone{0};
std::atomic<bool> gateway_up{true},manual_request{false},malformed_snapshot_mime{false},snapshot_read_timeout{false},reject_snapshot_then_disconnect{false},malformed_snapshot_then_disconnect{false};
std::atomic<unsigned> snapshot_timeouts{0};
std::mutex failed_lock;std::vector<uint32_t> failed_snapshots;
std::mutex request_lock;std::condition_variable request_cv;
struct Request {std::string id,conversation;uint32_t remote;};
std::vector<Request> plans,schedule_requests;
std::string cancelled_id;
bool first_inflight=false;
void ui(){assert(owner==std::this_thread::get_id());}
std::string json_str(const std::string& input,const std::string& key){
 auto marker="\""+key+"\":\"";auto pos=input.find(marker);assert(pos!=std::string::npos);
 pos+=marker.size();auto end=input.find('"',pos);assert(end!=std::string::npos);return input.substr(pos,end-pos);
}
FixtureReply json(std::string body){return {200,std::move(body),{{"Content-Type","application/json"}}};}
template<class F>void until(F predicate,int ms=7000){
 const auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);
 do {rio_esp_gateway_poll();if(predicate())return;vTaskDelay(5);}while(std::chrono::steady_clock::now()<end);
 std::fprintf(stderr,"gateway fixture timeout: snapshots=%u watch=%u cancels=%u replies=%u actions=%u\n",snapshots.load(),watch_polls.load(),cancel_calls.load(),ui_replies,ui_actions);assert(predicate());
}
uint32_t send(const char* text){ui();assert(ui_hook&&!model.chat_busy);model.chat_busy=true;model.chat_turn=0;std::strcpy(model.chat_outgoing,text);ui_hook(RIO_ACT_CHAT_SEND,0,ui_context);assert(model.chat_busy&&model.chat_turn);return model.chat_turn;}
void stop(){ui();assert(model.chat_busy);ui_hook(RIO_ACT_STOP,0,ui_context);model.chat_busy=false;model.chat_turn=0;}
}
FixtureReply fixture_request(const std::string& url,const std::string& method,const std::string& body,const std::map<std::string,std::string>& headers){
 assert(owner!=std::this_thread::get_id());assert(headers.at("Authorization")=="Bearer 012345678901234567890123456789012345");
 const auto path=url.substr(std::string("https://rio.fixture").size());
 if(path=="/v1/snapshot"){
   unsigned n=++snapshots;
   if(reject_snapshot_then_disconnect.exchange(false)){WiFi.linked=false;return {401,"{}",{{"Content-Type","application/json"}}};}
   if(malformed_snapshot_then_disconnect.exchange(false)){WiFi.linked=false;return {200,"{\"session_epoch\":",{{"Content-Type","application/json"}}};}
   if(snapshot_read_timeout){const auto attempt=++snapshot_timeouts;
    if(attempt%2==0)return {200,"{\"session_epoch\":",{{"Content-Type","application/json"}},HTTPC_ERROR_READ_TIMEOUT};
    return {HTTPC_ERROR_READ_TIMEOUT,"",{}};
   }
   if(!gateway_up.load()){
      std::lock_guard<std::mutex> guard(failed_lock);failed_snapshots.push_back(millis());
      return {503,"{}",{{"Content-Type","application/json"}}};
   }
   std::string proposal="null";
   if(priority_mode&&!approval_http_calls.load())proposal=R"({"id":91,"session_epoch":77,"state":"pending","expires_in_ms":15000,"action":"Read report","scope":"Fixture report","digest":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"})";
   auto snap=json("{\"session_epoch\":"+std::to_string(remote_epoch.load())+",\"seq\":"+std::to_string(n)+",\"service\":\"online\",\"tasks\":[],\"attachments\":[],\"proposal\":"+proposal+"}");
   if(malformed_snapshot_mime)return {200,snap.body,{{"Content-Type","application/json-malformed"}}};
   return snap;
 }
 if(path=="/v1/watch/snapshot"){
   ++watch_polls;
   if((priority_mode||phone_priority_mode)&&!release_watch.load()){
    std::unique_lock<std::mutex> lock(request_lock);watch_blocked=true;
    request_cv.wait_for(lock,std::chrono::seconds(2),[]{return release_watch.load();});
   }
   return json(R"({"weather":{"status":"unavailable"},"notifications":{"status":"available","unread":0,"items":[]},"device":{"fields":{}},"music":{"status":"unavailable","playing":false,"state":"unavailable","volume":50,"selected":null,"playlist":[],"position_ms":null}})");
 }
 if(path=="/v1/tasks/7/attachments/7/preview"){
   assert(slow_image_mode&&method=="GET");++image_calls;
   std::unique_lock<std::mutex> lock(request_lock);request_cv.wait_for(lock,std::chrono::seconds(2),[]{return release_document.load();});++image_returned;
   std::string pixels(51200,char(0x34));uint8_t digest[32];SHA256((const uint8_t*)pixels.data(),pixels.size(),digest);char hex[65]{};
   for(unsigned i=0;i<32;++i)snprintf(hex+2*i,3,"%02x",digest[i]);
   return {200,std::move(pixels),{{"Content-Type","application/octet-stream"},{"X-Width",malformed_image?"160junk":"160"},{"X-Height","160"},{"X-SHA256",hex}}};
 }
 if(path=="/v1/documents/root"){
   assert(slow_document_mode&&method=="GET");++document_calls;
   std::unique_lock<std::mutex> lock(request_lock);
   request_cv.wait_for(lock,std::chrono::seconds(2),[]{return release_document.load();});
   ++document_returned;
   return json(R"({"session_epoch":77,"root_id":"0123456789abcdef0123456789abcdef"})");
 }
 if(path=="/v1/watch/weather/refresh"){
   assert((priority_mode||phone_priority_mode||slow_weather_mode)&&method=="POST");const auto weather_index=++weather_calls;
   if(slow_phone_mode&&weather_index==1){std::unique_lock<std::mutex> lock(request_lock);request_cv.wait_for(lock,std::chrono::seconds(10),[]{return release_weather.load();});}
   if(slow_weather_mode){std::unique_lock<std::mutex> lock(request_lock);request_cv.wait_for(lock,std::chrono::seconds(2),[]{return release_watch.load();});}
   if(phone_priority_mode){if((!slow_phone_mode||weather_index>1)&&!phone_http_calls.load())++weather_before_phone;}
   else if(!stop_http_calls.load()||!approval_http_calls.load())++weather_before_controls;
   return json(R"({"ok":true})");
 }
 if(path=="/v1/phone/watch/request"){
   assert(phone_priority_mode&&method=="POST"&&json_str(body,"action")=="call.hangup"&&json_str(body,"target_id")=="fixture-call");if(slow_phone_mode){phone_entered=true;std::unique_lock<std::mutex> lock(request_lock);request_cv.wait_for(lock,std::chrono::seconds(5),[]{return release_phone.load();});}
   ++phone_http_calls;return json(R"({"ok":true})");
 }
 if(path=="/v1/proposals/91/decision"){
   assert(priority_mode&&method=="POST"&&json_str(body,"decision")=="reject");++approval_http_calls;
   return json(R"({"ok":true,"proposal":{"id":91,"session_epoch":77,"digest":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","state":"rejected"}})");
 }
 if(path=="/v1/actions"){assert(method=="POST");auto call=++stop_http_calls;
   if(task_receipt_mode){
    if(call==1)return {HTTPC_ERROR_READ_TIMEOUT,"",{}};
    if(call==2)return json(R"({"ok":true,"task_id":99})");
    if(call==3)return {409,R"({"ok":false,"error":"invalid_transition"})",{{"Content-Type","application/json"}}};
    if(call==4)return {503,R"({"ok":false,"error":"fixture_unavailable"})",{{"Content-Type","application/json"}}};
   }
   return json(R"({"ok":true,"task_id":7})");
 }
 if(path=="/v1/plan/cancel"){
   assert(method=="POST");std::lock_guard<std::mutex> lock(request_lock);
   cancelled_id=json_str(body,"request_id");assert(!plans.empty()&&cancelled_id==plans[0].id);
   ++cancel_calls;request_cv.notify_all();return json(R"({"ok":true,"status":"cancelled"})");
 }
 if(path=="/v1/watch/action"){
   assert(schedule_mode&&method=="POST");std::lock_guard<std::mutex> lock(request_lock);
   schedule_requests.push_back({json_str(body,"request_id"),json_str(body,"conversation_id"),uint32_t(std::stoul(headers.at("X-RIO-Session")))});
   if(schedule_requests.size()==1)return {503,"",{{"Content-Type","application/json"}}};
   return json(R"({"ok":true,"text":"action\ndaily_reminder","proposal":null})");
 }
 if(path=="/v1/plan"){
   assert(method=="POST");
   std::unique_lock<std::mutex> lock(request_lock);
   plans.push_back({json_str(body,"request_id"),json_str(body,"conversation_id"),uint32_t(std::stoul(headers.at("X-RIO-Session")))});
   if(plan_unknown_mode){
    if(plans.size()==1)return {503,"",{{"Content-Type","application/json"}}};
    if(plans.size()==2)return {503,R"({"ok":false,"error":"provider_offline"})",{{"Content-Type","application/json"}}};
    if(plans.size()==3)return {503,R"({"ok":true,"text":"false success","proposal":null})",{{"Content-Type","application/json"}}};
    return json(R"({"ok":true,"text":"fresh response","proposal":null})");
   }
   if(plans.size()==1){
      first_inflight=true;request_cv.notify_all();
      assert(request_cv.wait_for(lock,std::chrono::seconds(10),[]{return cancel_calls.load()>0;}));
      // Deliberately return a stale success; cancellation must fence it even
      // if transport or gateway had already produced an answer.
      return json(R"({"ok":true,"text":"old result must not appear","proposal":null})");
   }
   return json(R"({"ok":true,"text":"fresh response","proposal":null})");
 }
 assert(false);return json("{}");
}
extern "C" {
const RioModel* rio_app_model(){ui();return &model;}
bool rio_app_take_reconnect_request(){ui();return manual_request.exchange(false);}
bool rio_app_set_service_session(RioServiceHook h,void* c,bool connected,uint32_t epoch){
 ui();ui_hook=h;ui_context=c;model.online=connected;ui_epoch=connected?epoch:0;model.chat_busy=false;model.chat_turn=0;ui_turn=0;return true;
}
bool rio_app_set_service_session_transport(RioServiceHook h,void* c,bool connected,uint32_t epoch){ui();if(connected)++transport_rebinds;else ++transport_detaches;return rio_app_set_service_session(h,c,connected,epoch);}
void rio_app_clear_offline_cues(){ui();++offline_clears;}
bool rio_app_replace_tasks_scoped(uint32_t e,uint32_t seq,const RioTask*,uint8_t){ui();assert(e==ui_epoch);ui_seq=seq;return true;}
bool rio_app_set_attachments_scoped(uint32_t e,uint32_t,const RioAttachment*,uint8_t){ui();assert(e==ui_epoch);return true;}
bool rio_app_set_watch_services_scoped(uint32_t e,uint32_t,const RioWatchServices*){ui();assert(e==ui_epoch);return true;}
bool rio_app_set_approval_scoped(uint32_t,const RioApproval*){ui();return true;}
bool rio_app_approval_result(uint32_t e,uint32_t id,bool accepted){ui();if(priority_mode){assert(e==ui_epoch&&id==91&&accepted);++approval_receipts;}return true;}
bool rio_app_revoke_approval_scoped(uint32_t,uint32_t){ui();return true;}
uint32_t rio_app_pending_request_id(uint32_t id){ui();return id==7?9:0;}
bool rio_app_task_action_unconfirmed(uint32_t e,uint32_t id,uint32_t nonce){ui();assert(e==ui_epoch&&id==7&&nonce==9);++unknown_actions;return true;}
bool rio_app_task_action_result(uint32_t e,uint32_t id,uint32_t nonce,bool accepted){ui();assert(e==ui_epoch&&id==7&&nonce==9);if(!accepted){assert(task_receipt_mode);++rejected_actions;}else ++ui_actions;return true;}
uint32_t rio_app_preview_request_id(){ui();return image_calls.load()+1;}
bool rio_app_preview_failed(uint32_t epoch,uint32_t task,uint32_t aid,uint32_t nonce){ui();if(slow_image_mode){assert(nonce&&epoch==ui_epoch&&task==7&&aid==7);++image_errors;}return true;}
bool rio_app_set_preview_rgb565(uint32_t epoch,uint32_t task,uint32_t aid,uint32_t nonce,uint16_t w,uint16_t h,const uint8_t* p,uint32_t size){ui();if(slow_image_mode){assert(nonce&&epoch==ui_epoch&&task==7&&aid==7&&w==160&&h==160&&size==51200&&p[0]==0x34);++image_results;}return true;}
uint32_t rio_app_conversation_id(){ui();return 0;}
bool rio_app_end_conversation_scoped(uint32_t,uint32_t){ui();return true;}
bool rio_app_chat_started_scoped(uint32_t e,uint32_t* turn){ui();assert(e==ui_epoch&&model.chat_busy&&!model.chat_turn);model.chat_turn=++ui_turn;*turn=model.chat_turn;return true;}
bool rio_app_chat_reply_scoped(uint32_t e,uint32_t turn,bool ok,const char* text,const char* status){ui();assert(e==ui_epoch&&turn==model.chat_turn&&model.chat_busy&&(schedule_mode?ok==(ui_replies!=0):plan_unknown_mode?ok==(ui_replies>=3):ok));model.chat_busy=false;model.chat_turn=0;latest_reply=text;latest_status=status?status:"";++ui_replies;return true;}
bool rio_app_chat_abort_scoped(uint32_t,const char*){ui();model.chat_busy=false;model.chat_turn=0;return true;}
bool rio_app_feedback_scoped(uint32_t,RioState,const char*,const char*,bool){ui();return true;}
bool rio_documents_pending(uint32_t e,uint32_t nonce,RioDocRequest* out){ui();if(!slow_document_mode||!out||e!=ui_epoch||(nonce!=42&&nonce!=43))return false;*out={};out->epoch=e;out->nonce=nonce;out->op=RIO_DOC_ROOT;out->resource=true;return true;}
bool rio_documents_root_result(const RioDocRequest* req,const char* id){ui();if(!slow_document_mode)return false;assert(req->epoch==ui_epoch&&!strcmp(id,"0123456789abcdef0123456789abcdef"));++document_results;return true;}
bool rio_documents_list_result(const RioDocRequest*,const RioDocList*){ui();return false;}
bool rio_documents_manifest_result(const RioDocRequest*,const RioDocManifest*){ui();return false;}
bool rio_documents_summary_result(const RioDocRequest*,const RioDocSummary*){ui();return false;}
bool rio_documents_frame_result(const RioDocRequest*,const RioDocFrame*,const uint8_t*){ui();return false;}
bool rio_documents_error(const RioDocRequest*,const char*){ui();return false;}
}
int main(int argc,char** argv){
 owner=std::this_thread::get_id();
 RioEspGatewayConfig cfg{"fixture","pass","https://rio.fixture","-----BEGIN CERTIFICATE-----","012345678901234567890123456789012345"};
 // Temporary pressure during initial worker allocation must not permanently
 // disable the Watch services while the authenticated task link stays online.
 if(argc==2&&!strcmp(argv[1],"services_memory_recovery")){
  fixture_heap_fail_size=rio_wire::MAX_BODY;
  fixture_heap_fail_calloc_size=sizeof(rio_wire::IdMap);
  assert(rio_esp_gateway_start(cfg));
  until([]{return model.online&&ui_seq;});const auto original_epoch=ui_epoch;
  until([]{return fixture_heap_malloc_failures>0&&fixture_heap_calloc_failures>0;});
  const unsigned mb=fixture_heap_malloc_failures,mc=fixture_heap_calloc_failures;
  // Even explicit refresh events must not turn low-memory recovery into a spin.
  for(unsigned i=0;i<6;++i){rio_esp_gateway_refresh();vTaskDelay(50);rio_esp_gateway_poll();}
  assert(watch_polls==0&&fixture_heap_malloc_failures==mb&&fixture_heap_calloc_failures==mc);
  fixture_heap_fail_size=0;
  until([&]{return fixture_heap_calloc_failures>mc;},4500);
  assert(watch_polls==0&&fixture_heap_malloc_failures==mb);
  fixture_heap_fail_calloc_size=0;
  until([]{return watch_polls>0;},4500);
  assert(model.online&&ui_epoch==original_epoch);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS watch services recover after transient buffer/map allocation failure without restarting the session");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"slow_document_control")){
  slow_document_mode=true;assert(rio_esp_gateway_start(cfg));
  until([]{return model.online&&ui_seq;});const auto original_epoch=ui_epoch;
  ui_hook(RIO_ACT_DOCUMENT_REQUEST,42,ui_context);
  until([]{return document_calls==1;});
  ui_hook(RIO_ACT_STOP,7,ui_context);
  // A blocked document must not stop task controls or snapshot polling.
  // The original worker processes document I/O on the control thread.
  until([]{return ui_actions==1;},700);assert(document_returned==0);
  release_document=true;request_cv.notify_all();until([]{return document_results==1;});
  release_document=false;ui_hook(RIO_ACT_DOCUMENT_REQUEST,43,ui_context);
  until([]{return document_calls==2;});
  remote_epoch=78;until([&]{return model.online&&ui_epoch>original_epoch;},1500);
  release_document=true;request_cv.notify_all();until([]{return document_returned==2;});
  vTaskDelay(150);rio_esp_gateway_poll();assert(document_results==1);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS blocked document does not delay task stop or snapshot identity changes; stale reply discarded");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"slow_image_control")){
  slow_image_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});const auto original_epoch=ui_epoch;
  model.selected_task=7;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);until([]{return image_calls==1;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return ui_actions==1;},700);assert(image_returned==0);
  release_document=true;request_cv.notify_all();until([]{return image_results==1;});
  release_document=false;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);until([]{return image_calls==2;});
  remote_epoch=78;until([&]{return model.online&&ui_epoch>original_epoch;},1500);
  release_document=true;request_cv.notify_all();until([]{return image_returned==2;});
  vTaskDelay(150);rio_esp_gateway_poll();assert(image_results==1);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU slow image preview cannot starve task stop; stale image after epoch change discarded");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"image_error")){
  slow_image_mode=true;release_document=true;malformed_image=true;
  assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  model.selected_task=7;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);
  until([]{return image_errors==1;});assert(image_results==0&&image_calls==1);
  malformed_image=false;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);
  until([]{return image_results==1;});assert(image_errors==1&&image_calls==2);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU malformed legacy preview sends failure receipt; explicit retry succeeds");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"slow_weather_control")){
  slow_weather_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  ui_hook(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_WEATHER)<<16)|1,ui_context);until([]{return weather_calls==1;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return ui_actions==1;},700);assert(!release_watch);
  release_watch=true;request_cv.notify_all();rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU blocked weather refresh does not delay task Stop");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"task_receipts")){
  task_receipt_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return unknown_actions==1;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return unknown_actions==2;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return rejected_actions==1;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return unknown_actions==3;});
  ui_hook(RIO_ACT_STOP,7,ui_context);until([]{return ui_actions==1;});
  assert(stop_http_calls==5&&unknown_actions==3&&rejected_actions==1&&model.online);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU lost/invalid/503 task receipt uncertain; explicit structured 409 rejected; exact receipt accepted");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"image_oom")){
  slow_image_mode=true;release_document=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});const auto original=ui_epoch;
  const auto fails=fixture_heap_malloc_failures.load();fixture_heap_fail_preview=true;
  model.selected_task=7;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);
  until([&]{return fixture_heap_malloc_failures>fails;});until([]{return image_errors==1;},700);
  assert(image_calls==0&&image_results==0&&model.online&&ui_epoch==original);
  fixture_heap_fail_preview=false;fixture_heap_watch_size=51200;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);
  until([]{return image_results==1;});assert(image_errors==1&&image_calls==1&&ui_epoch==original&&fixture_heap_watched.load()==nullptr);
  // A buffer in the I/O worker must be released even if stop races the
  // pending response; the small receipt queue has no heap ownership leak.
  release_document=false;ui_hook(RIO_ACT_OPEN_ATTACHMENT,7,ui_context);
  until([]{return image_calls==2&&fixture_heap_watched.load()!=nullptr;});
  rio_esp_gateway_stop();release_document=true;request_cv.notify_all();shim_join();
  assert(!rio_esp_gateway_worker_active()&&fixture_heap_watched.load()==nullptr);
  puts("PASS MCU PSRAM preview allocation failure reports error without losing task link; retry and shutdown free buffers");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"snapshot_mime")){
  assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});const auto original_epoch=ui_epoch;
  malformed_snapshot_mime=true;until([]{return !model.online;},1800);
  malformed_snapshot_mime=false;manual_request=true;until([&]{return model.online&&ui_epoch>original_epoch;},2200);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());puts("PASS MCU MIME mismatch revokes service and exact valid media recovers");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"reject_disconnect")){
  assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  for(int malformed=0;malformed<2;malformed++){
   const auto origin=ui_epoch;const auto clears=offline_clears;
   if(malformed)malformed_snapshot_then_disconnect=true;else reject_snapshot_then_disconnect=true;
   until([]{return !model.online;});
   assert(!WiFi.linked&&transport_detaches==0&&offline_clears>clears);
   WiFi.linked=true;manual_request=true;until([&]{return model.online&&ui_epoch>origin;});
   assert(transport_rebinds==0);
  }
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS HTTP rejection and malformed snapshot revoke retained metadata after immediate Wi-Fi loss");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"plan_uncertain")){
  plan_unknown_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  send("local fixture lost reply");until([]{return ui_replies==1;});assert(latest_status=="Plan outcome unconfirmed; check Tasks or schedules");
  send("offline fixture");until([]{return ui_replies==2;});assert(latest_status=="Model not configured");
  send("contradictory receipt fixture");until([]{return ui_replies==3;});assert(latest_status=="Plan outcome unconfirmed; check Tasks or schedules");
  send("fresh fixture");until([]{return ui_replies==4;});assert(latest_reply=="fresh response");
  {std::lock_guard<std::mutex> lock(request_lock);assert(plans.size()==4&&plans[0].id!=plans[1].id&&plans[1].id!=plans[2].id&&plans[2].id!=plans[3].id);}
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());puts("PASS MCU lost plan response uncertain, known offline definite, no automatic replay");return 0;
 }
 if(argc==2&&(!strcmp(argv[1],"schedule_identity")||!strcmp(argv[1],"schedule_timeout"))){
  const bool timeout=!strcmp(argv[1],"schedule_timeout");
  schedule_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  auto submit=[&](uint32_t logical,uint32_t origin){model.profile_action_request_id=logical;model.profile_action_origin_epoch=origin;model.chat_busy=model.profile_busy=true;model.chat_turn=0;std::strcpy(model.chat_outgoing,"action\ndaily_reminder\n600\n0\nDaily reminder\nconfirm");ui_hook(RIO_ACT_CHAT_SEND,1,ui_context);};
  const auto origin=ui_epoch;submit(7,origin);until([]{return ui_replies==1;});
  if(timeout){
   const auto before=offline_clears;snapshot_read_timeout=true;until([]{return !model.online;});
   // ESP HTTP read timeout with Wi-Fi still linked is known transport
   // loss, not 401/503, TLS or malformed authenticated snapshot.
   assert(WiFi.linked&&transport_detaches==1&&offline_clears==before);
   until([]{return snapshot_timeouts>=2;});assert(offline_clears==before);
   snapshot_read_timeout=false;until([&]{return model.online&&ui_epoch>origin;});
   assert(transport_rebinds==1);
  }else{WiFi.linked=false;until([]{return !model.online;});WiFi.linked=true;until([&]{return model.online&&ui_epoch>origin;});}
  submit(7,origin);until([]{return ui_replies==2;});submit(8,ui_epoch);until([]{return ui_replies==3;});
  {std::lock_guard<std::mutex> lock(request_lock);assert(schedule_requests.size()==3&&schedule_requests[0].id==schedule_requests[1].id&&schedule_requests[2].id!=schedule_requests[1].id&&schedule_requests[0].conversation==schedule_requests[1].conversation&&schedule_requests[0].remote==77);}
  if(timeout){
   const auto old=ui_epoch,clears=offline_clears;snapshot_read_timeout=true;until([]{return !model.online;});
   gateway_up=false;snapshot_read_timeout=false;until([&]{return offline_clears>clears;});
   gateway_up=true;manual_request=true;until([&]{return model.online&&ui_epoch>old;});
   assert(transport_rebinds==1); // explicit HTTP rejection revokes retained data
   const auto next=ui_epoch,prior_clear=offline_clears;snapshot_read_timeout=true;until([]{return !model.online;});
   remote_epoch=78;snapshot_read_timeout=false;until([&]{return model.online&&ui_epoch>next;});
   assert(transport_rebinds==1&&offline_clears>prior_clear);
  }
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU reminder retry reuses action identity, not chat turn; new owner create gets new identity");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"phone_priority")){
  phone_priority_mode=true;assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq&&watch_blocked.load();});
  model.watch_services_seq=1;model.watch_services.phone.connected=true;model.watch_services.phone.control=true;model.watch_services.phone.state=RIO_CALL_ACTIVE;model.watch_services.phone.link_state=RIO_PHONE_LINK_CONNECTED;model.watch_services.phone.lease_seconds=300;std::strcpy(model.watch_services.phone.target_id,"fixture-call");
  for(unsigned i=0;i<4;i++)ui_hook(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_WEATHER)<<16)|1,ui_context);
  ui_hook(RIO_ACT_PHONE_HANGUP,1,ui_context);release_watch=true;request_cv.notify_all();
  until([]{return phone_http_calls==1&&weather_calls==4;},1500);assert(weather_before_phone==0);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());puts("PASS exact MCU call control prioritized ahead of auxiliary requests (fixture)");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"phone_inflight_priority")){
  phone_priority_mode=true;slow_phone_mode=true;release_watch=true;
  assert(rio_esp_gateway_start(cfg));until([]{return model.online&&ui_seq;});
  model.watch_services_seq=1;model.watch_services.phone.connected=true;model.watch_services.phone.control=true;model.watch_services.phone.state=RIO_CALL_ACTIVE;model.watch_services.phone.link_state=RIO_PHONE_LINK_CONNECTED;model.watch_services.phone.lease_seconds=300;std::strcpy(model.watch_services.phone.target_id,"fixture-call");
  ui_hook(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_WEATHER)<<16)|1,ui_context);until([]{return weather_calls==1;});
  const auto before=watch_polls.load();
  for(unsigned i=0;i<4;i++)ui_hook(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_WEATHER)<<16)|1,ui_context);
  // Let the control worker forward pending weather before queueing phone.
  until([&]{return watch_polls.load()>=before+2;});assert(weather_calls==1);
  ui_hook(RIO_ACT_PHONE_HANGUP,1,ui_context);until([]{return phone_entered.load();});
  release_weather=true;request_cv.notify_all();
  std::this_thread::sleep_for(std::chrono::milliseconds(350));
  assert(weather_calls==1&&weather_before_phone==0);
  release_phone=true;request_cv.notify_all();until([]{return phone_http_calls==1&&weather_calls>1;},1500);
  assert(weather_before_phone==0);rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS MCU in-flight phone control fences subsequent auxiliary weather work");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"control_priority")){
  priority_mode=true;assert(rio_esp_gateway_start(cfg));
  until([]{return model.online&&ui_seq&&watch_blocked.load();});
  // Fill the ordinary four-entry queue while the worker is in watch polling.
  // An owner stop must still be accepted and be the next HTTP control.
  for(unsigned i=0;i<4;i++)ui_hook(RIO_ACT_APP_ACTION,(uint32_t(RIO_APP_WEATHER)<<16)|1,ui_context);
  ui_hook(RIO_ACT_STOP,7,ui_context);
  ui_hook(RIO_ACT_REJECT,91,ui_context);
  release_watch=true;request_cv.notify_all();
  until([]{return ui_actions==1&&approval_receipts==1&&weather_calls==4;},1500);
  assert(stop_http_calls==1&&approval_http_calls==1&&weather_before_controls==0);
  rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());
  puts("PASS reserved task/approval controls cannot be starved by auxiliary queue saturation");return 0;
 }
 fixture_heap_fail_size=rio_wire::TASK_BODY;
 // If the mandatory snapshot buffer cannot be allocated, do not report a
 // running gateway that immediately dies; a later retry must remain possible.
 assert(!rio_esp_gateway_start(cfg));assert(!rio_esp_gateway_worker_active());
 fixture_heap_fail_size=0;fixture_heap_watch_size=rio_wire::TASK_BODY;
 assert(rio_esp_gateway_start(cfg));assert(fixture_heap_watched.load()!=nullptr);
 until([]{return model.online&&ui_seq;});const uint32_t first_epoch=ui_epoch;
 until([]{return watch_polls>0;});vTaskDelay(70);
 const auto input_time=std::chrono::steady_clock::now();ui_hook(RIO_ACT_STOP,7,ui_context);
 until([]{return ui_actions==1;},300);
 const auto latency=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-input_time).count();
 assert(latency<300);std::printf("PASS wakeable idle control fixture: %lld ms (mock HTTP, 5 ms UI poll)\n",(long long)latency);

 assert(send("first typed message")==1);
 until([]{std::lock_guard<std::mutex> lock(request_lock);return first_inflight;});
 auto before=snapshots.load();ui_hook(RIO_ACT_STOP,7,ui_context);
 // Status polling and task controls continue while a model request is blocked.
 until([&]{return ui_actions==2&&snapshots>before;});
 assert(ui_replies==0&&model.chat_busy);
 stop();assert(send("next typed message")==2);
 until([]{return ui_replies==1;});
 assert(latest_reply=="fresh response"&&cancel_calls==1&&!model.chat_busy);
 {
  std::lock_guard<std::mutex> lock(request_lock);
  assert(plans.size()==2&&plans[0].id!=plans[1].id&&plans[0].conversation==plans[1].conversation&&plans[0].remote==77);
 }
 // More than the old 16-conversation limit remains a single contextual chat.
 for(unsigned i=0;i<18;++i){send("continue context");until([&]{return ui_replies==i+2;});}
 {
  std::lock_guard<std::mutex> lock(request_lock);
  assert(plans.size()==20);
  for(size_t i=1;i<plans.size();++i)assert(plans[i].id!=plans[i-1].id&&plans[i].conversation==plans[0].conversation);
 }
 remote_epoch=78;until([&]{return ui_epoch>first_epoch;});assert(send("new authenticated session")==1);
 until([]{return ui_replies==20;});
 {
  std::lock_guard<std::mutex> lock(request_lock);
  assert(plans.size()==21&&plans.back().remote==78&&plans.back().conversation!=plans[0].conversation&&plans.back().id!=plans[0].id);
 }
 // A known physical Wi-Fi loss preserves only the explicit generic cue cache;
 // ordinary UI identity still advances. A different authenticated remote epoch
 // never rebinds the previous cache.
 const uint32_t before_wifi=ui_epoch;const unsigned prior_clear=offline_clears;
 WiFi.linked=false;until([]{return !model.online;});assert(transport_detaches==1&&offline_clears==prior_clear);
 WiFi.linked=true;until([&]{return model.online&&ui_epoch>before_wifi;});assert(transport_rebinds==1);
 const uint32_t old_link=ui_epoch;WiFi.linked=false;until([]{return !model.online;});
 remote_epoch=79;WiFi.linked=true;until([&]{return model.online&&ui_epoch>old_link;});
 assert(transport_detaches==2&&transport_rebinds==1&&offline_clears>prior_clear);
 std::printf("PASS known Wi-Fi loss retains generic cue scope; only same remote epoch rebinds; changed epoch clears\n");
 // Healthy Wi-Fi with a failing gateway must revoke immediately, then reduce
 // futile authenticated TLS retries without slowing the healthy polling path.
 const uint32_t before_failure=ui_epoch;const unsigned clear_before_failure=offline_clears;
 gateway_up=false;until([]{return !model.online;},2000);
 assert(offline_clears>clear_before_failure);
 until([]{std::lock_guard<std::mutex> guard(failed_lock);return failed_snapshots.size()>=3;},7000);
 {
   std::lock_guard<std::mutex> guard(failed_lock);
   assert(failed_snapshots[1]-failed_snapshots[0]>=850);
   assert(failed_snapshots[2]-failed_snapshots[1]>=1750);
   std::printf("PASS failed snapshots back off %u ms then %u ms; current session cleared\n",failed_snapshots[1]-failed_snapshots[0],failed_snapshots[2]-failed_snapshots[1]);
 }
 gateway_up=true;manual_request=true;until([&]{return model.online&&ui_epoch>before_failure;},2200);assert(!manual_request.load());
 const auto after_recovery=snapshots.load();until([&]{return snapshots>after_recovery;},1500);
 std::puts("PASS explicit reconnect wakes backoff and restores authenticated healthy poll cadence");
 rio_esp_gateway_stop();shim_join();assert(!rio_esp_gateway_worker_active());assert(fixture_heap_watched.load()==nullptr);
 {
  rio_wire::Snap parsed{};
  const std::string multi=R"({"session_epoch":1,"seq":1,"service":"online","tasks":[{"id":7,"state":"completed","kind":"files","progress":100,"title":"t","subtitle":"s","shots":1,"files":1,"can_resume":false,"can_stop":false}],"attachments":[{"id":1,"task_id":7,"is_image":true,"name":"a.png","size":10,"mime":"image/png"},{"id":2,"task_id":7,"is_image":false,"name":"b.txt","size":10,"mime":"text/plain"}],"proposal":null})";
  assert(rio_wire::Parser(multi.c_str(),multi.size()).snapshot(parsed));
  assert(parsed.attachment_count==2);
  const std::string dup=R"({"session_epoch":1,"seq":1,"service":"online","tasks":[{"id":7,"state":"completed","kind":"files","progress":100,"title":"t","subtitle":"s","shots":1,"files":1,"can_resume":false,"can_stop":false}],"attachments":[{"id":1,"task_id":7,"is_image":true,"name":"a.png","size":10,"mime":"image/png"},{"id":1,"task_id":7,"is_image":false,"name":"b.txt","size":10,"mime":"text/plain"}],"proposal":null})";
  assert(!rio_wire::Parser(dup.c_str(),dup.size()).snapshot(parsed));
  // Optional proposal task_id is security-sensitive: the parser returns -2
  // for duplicate keys, which must never be treated like an omitted ID.
  auto with_proposal=[&](const std::string& binding){
    std::string value=multi;auto pos=value.find("\"proposal\":null");assert(pos!=std::string::npos);
    value.replace(pos,15,std::string(R"("proposal":{"id":13,"expires_in_ms":90000,"scope":"Review exact file","action":"generate","digest":")")+std::string(64,'a')+R"(","state":"pending","session_epoch":1)"+binding+"}");
    return value;
  };
  const auto absent=with_proposal("");assert(rio_wire::Parser(absent.c_str(),absent.size()).snapshot(parsed)&&parsed.has_proposal&&parsed.proposal.task_id==0);
  const auto bound=with_proposal(R"(,"task_id":7)");assert(rio_wire::Parser(bound.c_str(),bound.size()).snapshot(parsed)&&parsed.proposal.task_id==7);
  const auto ambiguous=with_proposal(R"(,"task_id":7,"task_id":0)");assert(!rio_wire::Parser(ambiguous.c_str(),ambiguous.size()).snapshot(parsed));
  const auto escaped=with_proposal(R"(,"task_id":7,"task_\u0069d":0)");assert(!rio_wire::Parser(escaped.c_str(),escaped.size()).snapshot(parsed));
  // Optional outcome flag keeps the old FAILED wire state but cannot claim
  // uncertainty on an active/retryable task or accept ambiguous booleans.
  auto outcome=[&](const std::string& state,const std::string& field,bool stop=false){return std::string(R"({"session_epoch":1,"seq":1,"service":"online","tasks":[{"id":7,"state":")")+state+R"(","kind":"computer","progress":-1,"title":"Remote action","subtitle":"Check locally","shots":0,"files":0,"can_resume":false,"can_stop":)"+(stop?"true":"false")+field+R"(}],"attachments":[],"proposal":null})";};
  const auto unknown=outcome("failed",R"(,"outcome_unconfirmed":true)");assert(rio_wire::Parser(unknown.c_str(),unknown.size()).snapshot(parsed)&&parsed.tasks[0].outcome_unconfirmed);
  const auto old_failure=outcome("failed","");assert(rio_wire::Parser(old_failure.c_str(),old_failure.size()).snapshot(parsed)&&!parsed.tasks[0].outcome_unconfirmed);
  for(const auto& bad:{outcome("running",R"(,"outcome_unconfirmed":true)"),outcome("failed",R"(,"outcome_unconfirmed":true)",true),outcome("failed",R"(,"outcome_unconfirmed":"true")"),outcome("failed",R"(,"outcome_unconfirmed":true,"outcome_unconfirmed":false)")})assert(!rio_wire::Parser(bad.c_str(),bad.size()).snapshot(parsed));
  // Document wire strings must not pass malformed UTF-8 to the native labels.
  auto manifest=[&](const std::string& name){return std::string(R"({"session_epoch":1,"task_id":7,"attachment_id":2,"pages":1,"display_name":")")+name+R"(","kind":"pdf","sha256":")"+std::string(64,'a')+"\"}";};
  RioDocManifest dm{};
  const auto chinese=manifest("报告.pdf");assert(rio_doc_wire::Parser(chinese.c_str(),chinese.size()).manifest(1,dm)&&!strcmp(dm.name,"报告.pdf"));
  const auto escaped_name=manifest(R"(\u62a5\u544a.pdf)");assert(rio_doc_wire::Parser(escaped_name.c_str(),escaped_name.size()).manifest(1,dm)&&!strcmp(dm.name,"报告.pdf"));
  const auto emoji=manifest(R"(\ud83d\ude00.pdf)");assert(rio_doc_wire::Parser(emoji.c_str(),emoji.size()).manifest(1,dm)&&!strcmp(dm.name,"😀.pdf"));
  const auto invalid_surrogate=manifest(R"(\ud800.pdf)");assert(!rio_doc_wire::Parser(invalid_surrogate.c_str(),invalid_surrogate.size()).manifest(1,dm));
  for(const auto& invalid:{std::string("\xc0\xaf"),std::string("\x80"),std::string("\xed\xa0\x80"),std::string("\xf4\x90\x80\x80"),std::string("\xe2\x82")}){
    const auto malformed=manifest(invalid+".pdf");assert(!rio_doc_wire::Parser(malformed.c_str(),malformed.size()).manifest(1,dm));
  }
 }
 std::puts("PASS exact MCU gateway workers: blocked chat vs snapshot/task controls, cancel endpoint + stale reply fence, 20 typed turns in one context, reconnect identity isolation, clean cooperative shutdown");
}
