// Host Gateway coordinator. Owns session/epoch, queue priority, independent
// workers, request identities and bounded mailboxes. Only pump() (UI owner)
// applies typed results; workers never mutate the app or LVGL.
#include "rio_gateway_host.h"
#include "rio_doc_wire.h"
#include "rio_gateway_routes.h"
#include "rio_chat_text.h"
#include "rio_model_label.h"
#include "rio_gateway_http.h"
#include "rio_gateway_snapshot.h"
#include "rio_gateway_watch.h"
#include <cctype>
#include <nlohmann/json.hpp>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <random>
#include <map>
#include <set>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>
using namespace rio_gateway_host_detail;
using namespace std::chrono_literals;
struct RioGatewayHost::Impl {
    enum class Result { Waiting, Online, Offline, TransportLost };
    struct Event { RioAction action;uint32_t id,remote_epoch,local_epoch,nonce,task_id;std::string request_id;std::string watch_id;int volume=0;bool playing=false,paused=false;std::string proposal_digest; RioDocRequest document{}; };
    struct Ack {uint32_t epoch,id,nonce;bool accepted;bool approval=false,unconfirmed=false;};
    struct Preview {uint32_t epoch,task_id,attachment_id,nonce;uint16_t w,h;std::string pixels;};
    std::string base,token;std::mutex mutex;std::condition_variable cv;
    std::deque<Event> events,control_events,weather_work;
    // Keep priority visible even while the control worker owns an in-flight
    // request, not just while that request is sitting in the queue.
    bool control_inflight=false;
    struct ControlFlight {
        Impl* owner=nullptr;
        ~ControlFlight(){if(owner){{std::lock_guard lk(owner->mutex);owner->control_inflight=false;}owner->cv.notify_all();}}
    };
    std::deque<Ack> acks;struct DocResponse {rio_doc_wire::Result result;std::string pixels;uint32_t remote;};std::optional<DocResponse> doc_response;std::optional<Preview> preview;std::optional<Snap> pending;Result result=Result::Waiting;
    uint64_t received=0,consumed=0;uint32_t applied_epoch=0,applied_seq=0,local_epoch=0,retained_epoch=0;
    uint64_t requests=0;std::string nonce;uint32_t watch_seq=0;
    WatchProjection watch_projection;
    json last_watch;bool watch_paused=false;uint32_t proposal_id=0;std::string proposal_digest;bool terminate=false,online=false,refresh_requested=false;
    struct Chat {uint32_t remote_epoch,local_epoch,turn;std::string text,rid;bool profile=false;uint32_t origin_epoch=0;};
    struct ChatReply {uint32_t local_epoch,turn;bool ok;std::string text;std::string label;};
    struct ChatIdentity {uint32_t remote_epoch,local_epoch,turn;std::string rid;};
    std::optional<Chat> chat_work;std::optional<Event> doc_work;std::optional<ChatReply> chat_reply;std::optional<ChatIdentity> current_chat;
    std::deque<ChatIdentity> cancel_work;
    bool chat_busy=false;uint64_t chat_done=0;std::atomic<bool> cancel_chat{false};
    std::thread worker,chat_worker,cancel_worker;
    Impl(std::string b,std::string t):base(std::move(b)),token(std::move(t)){
        if(!trusted_loopback(base)||token.size()<16||token.size()>512||token.find_first_of("\r\n")!=std::string::npos)throw std::invalid_argument("gateway requires loopback URL and configured token (16..512 bytes)");
        std::random_device rng; nonce=std::to_string(rng())+"-"+std::to_string(rng());
        http_initialize();
        worker=std::thread([this]{run();});
        chat_worker=std::thread([this]{run_chat();});
        cancel_worker=std::thread([this]{run_chat_cancel();});
    }
    ~Impl(){
        {std::lock_guard lk(mutex);terminate=true;cancel_chat.store(true);events.clear();control_events.clear();weather_work.clear();doc_work.reset();}
        cv.notify_all();if(worker.joinable())worker.join();if(chat_worker.joinable())chat_worker.join();if(cancel_worker.joinable())cancel_worker.join();
        http_cleanup();
    }
    // A worker owns scheduling; the HTTP module owns the per-request transport.
    Reply request(const std::string& path,const json* data=nullptr,uint32_t epoch=0,long timeout=1500,bool chat_request=false){
        return http_request(base,token,path,data,epoch,timeout,chat_request?&cancel_chat:nullptr);
    }
    // The HTTP chat transfer has its own worker; cancellation has an
    // independent one too, so slow documents/snapshot requests cannot delay
    // server-side fencing. The local UI stops immediately even if the link
    // fails; the gateway still requires exact approval before any task runs.
    void stop_chat(){
      {std::lock_guard lk(mutex);cancel_chat.store(true);
       // The shared worker may still be fetching a document. If it has
       // not taken this chat, cancel the local queue slot immediately.
       // Under the same mutex, absence of a taken job proves no HTTP
       // request can have been sent, so do not manufacture a remote cancel.
       if(chat_work){chat_work.reset();current_chat.reset();chat_busy=false;++chat_done;}
       else if(current_chat){
        if(cancel_work.size()<8)cancel_work.push_back(std::move(*current_chat));
        current_chat.reset();
       }}
      cv.notify_all();
    }
    void run_chat_cancel(){
      for(;;){ChatIdentity c;
       {std::unique_lock lk(mutex);cv.wait(lk,[&]{return terminate||!cancel_work.empty();});
        if(terminate)return;c=std::move(cancel_work.front());cancel_work.pop_front();}
       json data={{"request_id",c.rid},{"session_epoch",c.remote_epoch}};
       (void)request(rio_gateway_routes::plan_cancel,&data,c.remote_epoch,2500);
      }
    }
    void run_document(const Event& e){
      DocResponse d{};d.result.request=e.document;d.remote=e.remote_epoch;char path[192],body[180];
      if(rio_doc_wire::request_path(e.document,e.request_id.c_str(),path,sizeof path,body,sizeof body)){
        json payload;const json* p=nullptr;if(body[0]){payload=json::parse(body);p=&payload;}
        auto r=request(path,p,e.remote_epoch,35000);
        if(r.status==200){
          if(e.document.op==RIO_DOC_PAGE){
            rio_doc_wire::FrameHeaders h{r.epoch.c_str(),r.task.c_str(),r.attachment.c_str(),r.page.c_str(),r.pages.c_str(),r.zoom.c_str(),r.x.c_str(),r.y.c_str(),r.width.c_str(),r.height.c_str(),r.sha.c_str()};
            d.result.ok=rio_doc_wire::frame(d.result,h,e.remote_epoch,r.body.size(),media_is(r,"application/octet-stream")&&sha256_hex(r.body)==r.sha);
            if(d.result.ok)d.pixels=std::move(r.body);
          }else if(media_is(r,"application/json"))d.result.ok=rio_doc_wire::decode(d.result,r.body.data(),r.body.size(),e.remote_epoch);
        }
      }
      {std::lock_guard lk(mutex);doc_response=std::move(d);}
        cv.notify_all();
    }
    void run_image_preview(const Event& e){
        if(!e.task_id||!e.id)return;
        auto r=request(rio_gateway_routes::task_prefix+std::to_string(e.task_id)+rio_gateway_routes::attachments_segment+std::to_string(e.id)+rio_gateway_routes::preview_suffix,nullptr,e.remote_epoch);
        Preview result{e.local_epoch,e.task_id,e.id,e.nonce,0,0,{}};
        if(r.status==200&&media_is(r,"application/octet-stream")&&r.width=="160"&&r.height=="160"&&r.body.size()==51200&&r.sha==sha256_hex(r.body)){
            result.w=result.h=160;result.pixels=std::move(r.body);
        }
        {std::lock_guard lk(mutex);preview=std::move(result);}cv.notify_all();
    }
    void run_chat(){
        for(;;){
            Chat c;std::optional<Event> document;
            // Match target MCU: long previews share the bounded chat worker,
            // never the task/approval control and snapshot polling worker.
            {std::unique_lock lk(mutex);cv.wait(lk,[&]{return terminate||chat_work.has_value()||doc_work.has_value()||(!weather_work.empty()&&control_events.empty()&&!control_inflight);});if(terminate)return;
             if(chat_work){c=std::move(*chat_work);chat_work.reset();}
             else if(doc_work){document=std::move(doc_work);doc_work.reset();}
             else{document=std::move(weather_work.front());weather_work.pop_front();}}
            if(document){
              if(document->action==RIO_ACT_OPEN_ATTACHMENT)run_image_preview(*document);
              else if(document->action==RIO_ACT_APP_ACTION){json data=json::object();(void)request(rio_gateway_routes::weather_refresh,&data,document->remote_epoch,15000);}
              else run_document(*document);continue;
            }
            json body={{"request_id",c.rid},{"conversation_id","watch-"+nonce+"-"+std::to_string(c.origin_epoch?c.origin_epoch:c.local_epoch)},{"message",c.text},{"session_epoch",c.remote_epoch}};
            const bool attempted=!cancel_chat.load();
            auto r=attempted?request(c.profile?(c.text.rfind("action\n",0)==0?rio_gateway_routes::watch_action:rio_gateway_routes::watch_profile):rio_gateway_routes::plan,&body,c.remote_epoch,24000,true):Reply{};
            // A free-form plan may commit a local fast path before losing
            // its reply. Preserve uncertainty, never suggest blindly retrying.
            ChatReply result{c.local_epoch,c.turn,false,!c.profile&&attempted?"Plan outcome unconfirmed; check Tasks or schedules":"Model unavailable"};
            try{if(!media_is(r,"application/json"))throw std::runtime_error("invalid response type");auto j=parse_snapshot_json(r.body);
                if(r.status==200&&j.at("ok").get<bool>()&&j.at("text").is_string()){
                    result.ok=true;result.text=j.at("text").get<std::string>();
                    auto engine=j.value("engine",std::string()),provider=j.value("model_provider",std::string());result.label=rio_model_label(engine.c_str(),provider.c_str());
                }else if(j.value("error",std::string())=="provider_offline")result.text="Model not configured";
                else if(j.value("error",std::string())=="conversation_busy")result.text="Previous request still finishing";
            }catch(const std::exception&){}
            {std::lock_guard lk(mutex);chat_reply=std::move(result);chat_busy=false;++chat_done;}
            cv.notify_all();
        }
    }
    void run(){
        for(;;){
            uint64_t cycle_chat_done;
            { std::unique_lock lk(mutex); if(terminate)return;cycle_chat_done=chat_done;refresh_requested=false; }
            // Own task/approval controls have dedicated capacity, and each
            // next request rechecks priority even after a blocked auxiliary I/O.
            // Bound each burst so frequent media/weather requests cannot starve snapshots.
            for(unsigned processed=0;processed<8;++processed){
                Event e{};ControlFlight flight{};
                {std::lock_guard lk(mutex);if(terminate)return;
                 const bool priority=!control_events.empty();
                 auto& queue=priority?control_events:events;
                 if(queue.empty())break;e=std::move(queue.front());queue.pop_front();
                 if(priority){control_inflight=true;flight.owner=this;}}
                if(e.action==RIO_ACT_APPROVE||e.action==RIO_ACT_REJECT){
                  json body={{"request_id",e.request_id},{"session_epoch",e.remote_epoch},{"digest",e.proposal_digest},{"decision",e.action==RIO_ACT_APPROVE?"approve":"reject"}};
                  auto r=request(rio_gateway_routes::proposal_prefix+std::to_string(e.id)+rio_gateway_routes::decision_suffix,&body,e.remote_epoch);
                  bool accepted=false;try{if(!media_is(r,"application/json"))throw std::runtime_error("invalid response type");auto j=parse_snapshot_json(r.body);const auto& proposal=j.at("proposal");
                    const auto state=proposal.at("state").get<std::string>();
                    accepted=r.status==200&&j.at("ok").get<bool>()&&u32(proposal.at("id"))==e.id&&u32(proposal.at("session_epoch"))==e.remote_epoch&&proposal.at("digest").get<std::string>()==e.proposal_digest&&
                      (e.action==RIO_ACT_APPROVE?(state=="submitted"||state=="awaiting_operator"):state=="rejected");
                  }catch(const std::exception&){}
                  {std::lock_guard lk(mutex);acks.push_back({e.local_epoch,e.id,0,accepted,true});}
                  continue;
                }
                if(e.action==RIO_ACT_APP_ACTION&&e.id==((uint32_t(RIO_APP_WEATHER)<<16)|1)){
                  // Auxiliary refresh must never monopolize task/approval I/O.
                  {std::lock_guard lk(mutex);if(weather_work.size()<12)weather_work.push_back(std::move(e));}cv.notify_all();continue;
                }
                if((e.action==RIO_ACT_PHONE_ANSWER||e.action==RIO_ACT_PHONE_HANGUP)&&!e.watch_id.empty()){
                  json data={{"request_id",e.request_id},{"action",e.action==RIO_ACT_PHONE_ANSWER?"call.answer":"call.hangup"},{"target_id",e.watch_id},{"value",nullptr}};
                  (void)request(rio_gateway_routes::phone_request,&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_NOTIFICATION_READ&&!e.watch_id.empty()){
                  json data={{"id",e.watch_id}};(void)request(rio_gateway_routes::notification_read,&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_TRACK_SELECT||e.action==RIO_ACT_PLAY_PAUSE||e.action==RIO_ACT_TRACK_NEXT||e.action==RIO_ACT_TRACK_PREV||e.action==RIO_ACT_VOLUME_UP||e.action==RIO_ACT_VOLUME_DOWN){
                  json data;
                  if(e.action==RIO_ACT_TRACK_SELECT){if(e.watch_id.empty())continue;data={{"action","select"},{"id",e.watch_id}};}
                  else if(e.action==RIO_ACT_PLAY_PAUSE)data={{"action",e.playing?"pause":e.paused?"resume":"play"}};
                  else if(e.action==RIO_ACT_TRACK_NEXT)data={{"action","next"}};
                  else if(e.action==RIO_ACT_TRACK_PREV)data={{"action","previous"}};
                  else data={{"action","volume"},{"volume",e.volume}};
                  (void)request(rio_gateway_routes::music_control,&data,e.remote_epoch);continue;
                }
                const char* cmd=e.action==RIO_ACT_CONTINUE?"resume":e.action==RIO_ACT_STOP?"cancel":nullptr;
                if(!cmd||!e.id)continue;
                json body={{"request_id",e.request_id},{"action",cmd},{"task_id",e.id},{"session_epoch",e.remote_epoch}};
                auto r=request(rio_gateway_routes::actions,&body);
                bool accepted=false,rejected=false;
                try{if(!media_is(r,"application/json"))throw std::runtime_error("invalid response type");auto ack=parse_snapshot_json(r.body);
                    const bool ok=ack.at("ok").get<bool>();
                    accepted=r.status==200&&ok&&u32(ack.at("task_id"))==e.id;
                    rejected=r.status>=400&&r.status<500&&!ok&&ack.at("error").is_string()&&!ack.at("error").get<std::string>().empty();
                }catch(const std::exception&){}
                {std::lock_guard lk(mutex);acks.push_back({e.local_epoch,e.id,e.nonce,accepted,false,!accepted&&!rejected});}
            }
            auto r=request(rio_gateway_routes::snapshot);
            std::optional<Snap> next; if(r.status==200&&media_is(r,"application/json"))try{next=decode(parse_snapshot_json(r.body));}catch(const std::exception&){}
            if(next){auto start=std::chrono::steady_clock::now();auto w=request(rio_gateway_routes::watch_snapshot,nullptr,next->epoch);
                if(w.status==200&&media_is(w,"application/json"))try{next->watch=parse_snapshot_json(w.body);next->watch["_local_gateway_latency_ms"]=std::min<int64_t>(600000,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());}catch(const std::exception&){}}

            {std::lock_guard lk(mutex);pending=std::move(next);result=pending?Result::Online:r.transport_unavailable?Result::TransportLost:Result::Offline;received++;}
            cv.notify_all();
            std::unique_lock lk(mutex);cv.wait_for(lk,250ms,[&]{return terminate||refresh_requested||!control_events.empty()||!events.empty()||chat_done!=cycle_chat_done;});if(terminate)return;
        }
    }
};
RioGatewayHost::RioGatewayHost(std::string e,std::string t):impl_(std::make_unique<Impl>(std::move(e),std::move(t))){}
RioGatewayHost::~RioGatewayHost(){rio_app_clear_offline_cues();}
void RioGatewayHost::enqueue(RioAction a,uint32_t id,void* ctx){
    auto& i=*static_cast<RioGatewayHost*>(ctx)->impl_;
    if(a==RIO_ACT_CHAT_SEND){
      std::string text=rio_app_model()->chat_outgoing;
      auto self=static_cast<RioGatewayHost*>(ctx);
      if(!self->start_chat(text))rio_app_chat_abort_scoped(i.local_epoch,"Model unavailable");
      return;
    }
    if(a==RIO_ACT_DOCUMENT_REQUEST){
      RioDocRequest q{};if(!rio_documents_pending(i.local_epoch,id,&q))return;
      std::lock_guard lk(i.mutex);
      if(!i.online||i.result!=Impl::Result::Online){rio_documents_error(&q,"Watch link busy");return;}
      Impl::Event e{};e.action=a;e.id=id;e.remote_epoch=i.applied_epoch;e.local_epoch=i.local_epoch;e.request_id=i.nonce+"-doc-"+std::to_string(++i.requests);e.document=q;
      i.doc_work=std::move(e);i.cv.notify_all();return; // newest preview only; old nonces remain fenced
    }
    if(a==RIO_ACT_OPEN_ATTACHMENT){
      auto* model=rio_app_model();const auto task=model->selected_task;const auto nonce=rio_app_preview_request_id();
      if(!task||!id||!nonce)return;
      std::lock_guard lk(i.mutex);if(!i.online||i.result!=Impl::Result::Online){rio_app_preview_failed(i.local_epoch,task,id,nonce);return;}
      Impl::Event e{};e.action=a;e.id=id;e.task_id=task;e.nonce=nonce;e.remote_epoch=i.applied_epoch;e.local_epoch=i.local_epoch;
      i.doc_work=std::move(e);i.cv.notify_all();return;
    }
    if(a==RIO_ACT_STOP&&!id){i.stop_chat();return;}
    if(a==RIO_ACT_TALK_START||a==RIO_ACT_TALK_END){auto turn=rio_app_conversation_id();if(turn){rio_app_conversation_feedback(i.local_epoch,turn,RIO_IDLE,"Microphone not connected","",false);rio_app_end_conversation_scoped(i.local_epoch,turn);}return;}
    if(a==RIO_ACT_APPROVE||a==RIO_ACT_REJECT){
      std::lock_guard lk(i.mutex);
      if(!id||id!=i.proposal_id||i.proposal_digest.empty()||i.result!=Impl::Result::Online||i.control_events.size()>=4){rio_app_approval_result(i.local_epoch,id,false);return;}
      Impl::Event e{a,id,i.applied_epoch,i.local_epoch,0,0,i.nonce+"-decision-"+std::to_string(++i.requests)};
      e.proposal_digest=i.proposal_digest;i.control_events.push_back(std::move(e));i.cv.notify_all();return;
    }
    const bool service_action=(a==RIO_ACT_APP_ACTION&&id==((uint32_t(RIO_APP_WEATHER)<<16)|1))||a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP||a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT||a==RIO_ACT_PLAY_PAUSE||a==RIO_ACT_TRACK_NEXT||a==RIO_ACT_TRACK_PREV||a==RIO_ACT_VOLUME_UP||a==RIO_ACT_VOLUME_DOWN;
    if(!service_action&&(a!=RIO_ACT_CONTINUE&&a!=RIO_ACT_STOP||!id))return;
    std::lock_guard lk(i.mutex);
    const bool task_control=!service_action;
    const bool phone_control=a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP;
    const bool priority=task_control||phone_control;
    auto& queue=priority?i.control_events:i.events;
    if(i.result!=Impl::Result::Online||queue.size()>=(priority?4:12)){
      if(task_control)rio_app_task_action_result(i.local_epoch,id,rio_app_pending_request_id(id),false);
      else if(phone_control)rio_app_feedback_scoped(i.local_epoch,RIO_IDLE,"Watch link busy","",false);
      return;
    }
    if(service_action){
      auto* model=rio_app_model();
      std::string remote=a==RIO_ACT_NOTIFICATION_READ?i.watch_projection.notice_id(id):a==RIO_ACT_TRACK_SELECT?i.watch_projection.track_id(id):"";
      if(a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP){
        if(id!=model->watch_services_seq||!(a==RIO_ACT_PHONE_ANSWER?rio_phone_can_answer(&model->watch_services.phone):rio_phone_can_hangup(&model->watch_services.phone)))return;
        remote=model->watch_services.phone.target_id;
      }
      if((a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT)&&remote.empty())return;
      int volume=model->watch_services.music_volume;if(volume>100)volume=model->volume;
      volume=std::max(0,std::min(100,volume+(a==RIO_ACT_VOLUME_UP?5:a==RIO_ACT_VOLUME_DOWN?-5:0)));
      queue.push_back({a,id,i.applied_epoch,i.local_epoch,0,0,i.nonce+"-"+std::to_string(++i.requests),remote,volume,model->watch_services.music_playing,i.watch_paused});i.cv.notify_all();return;
    }
    auto nonce=rio_app_pending_request_id(id);
    if(!nonce)return;
    uint32_t task_id=id;
    if(!task_id)return;
    queue.push_back({a,id,i.applied_epoch,i.local_epoch,nonce,task_id,i.nonce+"-"+std::to_string(++i.requests)});i.cv.notify_all();
}
void RioGatewayHost::pump(){
 if(rio_app_take_reconnect_request()){auto& i=*impl_;{std::lock_guard lk(i.mutex);i.refresh_requested=true;}i.cv.notify_all();}
    auto& i=*impl_;
    std::optional<Snap> s;Impl::Result result;std::deque<Impl::Ack> acks;std::optional<Impl::Preview> preview;std::optional<Impl::ChatReply> chat;std::optional<Impl::DocResponse> document;
    {std::lock_guard lk(i.mutex);if(i.received==i.consumed&&!i.chat_reply&&!i.doc_response&&!i.preview)return;i.consumed=i.received;result=i.result;s=i.pending;acks.swap(i.acks);preview.swap(i.preview);chat.swap(i.chat_reply);document.swap(i.doc_response);}
    // Match the MCU worker: a regressing task/proposal sequence or a change
    // of digest for the same proposal is a protocol fault, not transport loss.
    // Do not apply any receipts, previews or proposal state from that snapshot.
    if(s&&i.online&&s->epoch==i.applied_epoch&&
       (s->seq<i.applied_seq||(s->seq>i.applied_seq&&s->proposal&&
        s->proposal->model.id==i.proposal_id&&s->proposal->digest!=i.proposal_digest))){
        result=Impl::Result::Offline;s.reset();
    }
    if(result!=Impl::Result::Online||!s){
        i.stop_chat();
        const bool transport=result==Impl::Result::TransportLost;
        if(i.online){
          if(transport){i.retained_epoch=i.applied_epoch;rio_app_set_service_session_transport(nullptr,nullptr,false,i.local_epoch);}
          else{rio_app_set_service_session(nullptr,nullptr,false,i.local_epoch);i.retained_epoch=0;}
        }
        if(!transport){i.retained_epoch=0;rio_app_clear_offline_cues();}
        {std::lock_guard lk(i.mutex);i.events.clear();i.control_events.clear();i.weather_work.clear();i.doc_work.reset();}
        i.watch_projection.clear_mappings();i.online=false;i.applied_epoch=i.applied_seq=0;return;
    }
    if(chat&&i.online&&s->epoch==i.applied_epoch&&chat->local_epoch==i.local_epoch){
        // The shared UI helper validates UTF-8 and visibly marks shortened
        // replies; do not silently byte-truncate before handing it the text.
        rio_app_chat_reply_scoped(i.local_epoch,chat->turn,chat->ok,chat->text.c_str(),
            chat->ok?(chat->label.empty()?"RIO":chat->label.c_str()):chat->text.c_str());
        {std::lock_guard lk(i.mutex);if(i.current_chat&&i.current_chat->local_epoch==chat->local_epoch&&i.current_chat->turn==chat->turn)i.current_chat.reset();}
    }
    for(auto& a:acks) if(a.epoch==i.local_epoch&&i.online){if(a.approval)rio_app_approval_result(a.epoch,a.id,a.accepted);else if(a.unconfirmed)rio_app_task_action_unconfirmed(a.epoch,a.id,a.nonce);else rio_app_task_action_result(a.epoch,a.id,a.nonce,a.accepted);}
    if(preview&&i.online&&s->epoch==i.applied_epoch&&preview->epoch==i.local_epoch){
      if(preview->w&&preview->h)rio_app_set_preview_rgb565(preview->epoch,preview->task_id,preview->attachment_id,preview->nonce,preview->w,preview->h,
        reinterpret_cast<const uint8_t*>(preview->pixels.data()),uint32_t(preview->pixels.size()));
      else rio_app_preview_failed(preview->epoch,preview->task_id,preview->attachment_id,preview->nonce);
    }
    if(!i.online||s->epoch!=i.applied_epoch){
        i.stop_chat();
        {std::lock_guard lk(i.mutex);i.events.clear();i.control_events.clear();i.weather_work.clear();i.doc_work.reset();}
        if(i.online)rio_app_set_service_session(nullptr,nullptr,false,i.local_epoch);
        if(i.local_epoch==UINT32_MAX)throw std::runtime_error("gateway session epoch exhausted");
        const bool retain=!i.online&&i.retained_epoch&&i.retained_epoch==s->epoch;
        ++i.local_epoch;
        if(!(retain?rio_app_set_service_session_transport(enqueue,this,true,i.local_epoch):rio_app_set_service_session(enqueue,this,true,i.local_epoch)))return;
        i.retained_epoch=0;i.online=true;
        i.applied_seq=0;i.watch_seq=0;i.watch_projection.reset();i.last_watch=nullptr;i.watch_paused=false;i.proposal_id=0;i.proposal_digest.clear();
    }
    if(!i.watch_seq||s->watch!=i.last_watch){
      auto watch=i.watch_projection.watch_data(s->watch);
      i.watch_paused=false;
      try{i.watch_paused=s->watch.is_object()&&s->watch.contains("music")&&s->watch["music"].value("state",std::string())=="paused";}catch(const std::exception&){}
      if(i.watch_seq<UINT32_MAX){
       auto seq=++i.watch_seq;
       if(!rio_app_set_watch_services_scoped(i.local_epoch,seq,&watch)){
        // Do not keep actionable mappings for a snapshot that the app rejected.
        watch={};watch.music_position_ms=-1;watch.music_volume=255;i.watch_paused=false;
        rio_app_set_watch_services_scoped(i.local_epoch,seq,&watch);
       }
       i.watch_projection.prune_watch_ids(watch);
      }
      i.last_watch=s->watch;
    }
    if(document&&i.online&&s->epoch==i.applied_epoch&&document->remote==i.applied_epoch&&document->result.request.epoch==i.local_epoch)
      rio_doc_wire::apply(document->result,reinterpret_cast<const uint8_t*>(document->pixels.data()));
    if(s->epoch==i.applied_epoch&&s->seq<=i.applied_seq)return;
    if(!rio_app_replace_tasks_scoped(i.local_epoch,s->seq,s->tasks.data(),uint8_t(s->tasks.size()))||!rio_app_set_attachments_scoped(i.local_epoch,s->seq,s->attachments.data(),uint8_t(s->attachments.size()))){
        rio_app_set_service_session(nullptr,nullptr,false,i.local_epoch);i.online=false;return;
    }
    // Watch services have their own cadence, but approvals and tasks are
    // one monotonically sequenced stream. Equal-sequence repeats cannot
    // replace the approval currently under review.
    if(!s->proposal){if(i.proposal_id)rio_app_revoke_approval_scoped(i.local_epoch,i.proposal_id);i.proposal_id=0;i.proposal_digest.clear();}
    else if(s->proposal->model.id!=i.proposal_id){
      if(i.proposal_id)rio_app_revoke_approval_scoped(i.local_epoch,i.proposal_id);
      if(rio_app_set_approval_scoped(i.local_epoch,&s->proposal->model)){i.proposal_id=s->proposal->model.id;i.proposal_digest=s->proposal->digest;}
    }
    i.applied_epoch=s->epoch;i.applied_seq=s->seq;
}
bool RioGatewayHost::sync(unsigned ms){
    auto& i=*impl_;
    {std::unique_lock lk(i.mutex);auto prev=i.received;if(!i.cv.wait_for(lk,std::chrono::milliseconds(ms),[&]{return i.received!=prev;}))return false;}
    pump();return i.online;
}

bool RioGatewayHost::start_chat(std::string text){
    auto& i=*impl_;if(text.empty()||text.size()>512||!i.online)return false;
    uint32_t turn=0;
    {std::lock_guard lk(i.mutex);if(i.chat_busy||i.cancel_work.size()>=8||i.result!=Impl::Result::Online)return false;
     if(!rio_app_chat_started_scoped(i.local_epoch,&turn)||!turn)return false;
     const auto* model=rio_app_model();const auto action_id=model->profile_action_request_id;
     const auto origin=action_id&&model->profile_action_origin_epoch?model->profile_action_origin_epoch:i.local_epoch;
     const auto rid=action_id?i.nonce+"-schedule-"+std::to_string(origin)+"-"+std::to_string(action_id):i.nonce+"-chat-"+std::to_string(++i.requests);
     i.cancel_chat.store(false);i.chat_busy=true;i.chat_work=Impl::Chat{i.applied_epoch,i.local_epoch,turn,std::move(text),rid};
     i.chat_work->profile=model->profile_busy;i.chat_work->origin_epoch=origin;
     i.current_chat=Impl::ChatIdentity{i.applied_epoch,i.local_epoch,turn,i.chat_work->rid};}
    i.cv.notify_all();return true;
}
bool RioGatewayHost::chat(std::string text){
    if(text.empty()||text.size()>512)return false;
    rio_app_set_chat_draft(text.c_str());return rio_app_chat_send();
}
bool RioGatewayHost::chat_sync(unsigned ms){
    auto& i=*impl_;{std::unique_lock lk(i.mutex);if(i.chat_busy&&!i.cv.wait_for(lk,std::chrono::milliseconds(ms),[&]{return !i.chat_busy;}))return false;}
    pump();return i.online&&!rio_app_model()->chat_busy;
}
