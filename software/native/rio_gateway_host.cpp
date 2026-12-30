#include "rio_gateway_host.h"
#include "rio_doc_wire.h"
#include "rio_gateway_routes.h"
#include "rio_chat_text.h"
#include "rio_model_label.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#else
#include <curl/curl.h>
#include <openssl/sha.h>
#endif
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
using json=nlohmann::json;
using namespace std::chrono_literals;
namespace {
constexpr size_t MAX_RESPONSE=512*1024; // one 466×466 RGB565 document frame, bounded
struct Reply { long status=0; bool transport_unavailable=false; std::string body,width,height,sha,content_type,epoch,task,attachment,page,pages,zoom,x,y;
 std::optional<size_t> declared_length;bool chunked=false;std::set<std::string> critical_headers;
};
bool media_is(const Reply& r,const char* type){
 const size_t n=std::strlen(type);if(r.content_type.size()<n)return false;
 for(size_t i=0;i<n;++i)if(std::tolower((unsigned char)r.content_type[i])!=std::tolower((unsigned char)type[i]))return false;
 size_t i=n;while(i<r.content_type.size()&&(r.content_type[i]==' '||r.content_type[i]=='\t'))++i;
 return i==r.content_type.size()||r.content_type[i]==';';
}
bool complete_body(const Reply& r){return !r.declared_length||*r.declared_length==r.body.size();}
size_t header_receive(char* p,size_t a,size_t b,void* ctx){
    auto n=a*b;auto& r=*static_cast<Reply*>(ctx);
    if(n>2048)return 0;
    std::string l(p,n);
    if(l.rfind("HTTP/",0)==0){r=Reply{};return n;} // interim HTTP headers never leak into the final response
    auto at=l.find(':');if(at==std::string::npos)return n;
    auto key=l.substr(0,at),v=l.substr(at+1);
    for(auto& c:key)c=char(std::tolower(static_cast<unsigned char>(c)));
    auto first=v.find_first_not_of(" \t\r\n"),last=v.find_last_not_of(" \t\r\n");
    v=first==std::string::npos?"":v.substr(first,last-first+1);
    std::string* dest=nullptr;
    if(key=="x-width")dest=&r.width;else if(key=="x-height")dest=&r.height;else if(key=="x-sha256")dest=&r.sha;else if(key=="content-type")dest=&r.content_type;else if(key=="x-rio-session")dest=&r.epoch;else if(key=="x-task-id")dest=&r.task;else if(key=="x-attachment-id")dest=&r.attachment;else if(key=="x-page")dest=&r.page;else if(key=="x-pages")dest=&r.pages;else if(key=="x-zoom")dest=&r.zoom;else if(key=="x-tile-x")dest=&r.x;else if(key=="x-tile-y")dest=&r.y;
    if(dest||key=="content-length"||key=="transfer-encoding"){
      // The local Gateway emits each protocol/framing field exactly once.
      // Reject ambiguous duplicate headers rather than silently picking one.
      if(v.empty()||!r.critical_headers.insert(key).second)return 0;
      if(dest)*dest=v;
      else if(key=="content-length"){
        if(r.chunked||v.find_first_not_of("0123456789")!=std::string::npos)return 0;
        size_t length=0;for(char c:v){if(length>(MAX_RESPONSE-size_t(c-'0'))/10)return 0;length=10*length+size_t(c-'0');}r.declared_length=length;
      }else{
        for(auto& c:v)c=char(std::tolower((unsigned char)c));if(r.declared_length||v!="chunked")return 0;r.chunked=true;
      }
    }
    return n;
}
std::string sha256_hex(const std::string& s){
    unsigned char hash[32]{};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return {};
    NTSTATUS rc=BCryptHash(alg,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())),ULONG(s.size()),hash,sizeof hash);
    BCryptCloseAlgorithmProvider(alg,0);if(rc<0)return {};
#else
    SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),hash);
#endif
    constexpr char h[]="0123456789abcdef";std::string out;out.reserve(64);
    for(auto c:hash){out+=h[c>>4];out+=h[c&15];}return out;
}
size_t receive(char* p,size_t s,size_t n,void* ctx) {
    size_t bytes=s*n; auto& out=*static_cast<std::string*>(ctx);
    if(bytes>MAX_RESPONSE-out.size())return 0;
    out.append(p,bytes);return bytes;
}
bool trusted_loopback(const std::string& s) {
    const std::string prefix="http://127.0.0.1:";
    if(s.rfind(prefix,0)!=0 || s.size()<=prefix.size()) return false;
    auto port=s.substr(prefix.size());
    if(port.size()>5||port.find_first_not_of("0123456789")!=std::string::npos)return false;
    return std::stoul(port)>0&&std::stoul(port)<=65535;
}
template<size_t N> bool text_field(char (&dst)[N],const json& v){
    if(!v.is_string()) return false;
    const auto& s=v.get_ref<const std::string&>();
    if(s.size()>=N||s.find('\0')!=std::string::npos)return false;
    std::memcpy(dst,s.data(),s.size());dst[s.size()]=0;return true;
}
uint32_t u32(const json& v){
    if(!v.is_number_integer())throw std::runtime_error("invalid integer");
    auto n=v.get<int64_t>();if(n<0||n>UINT32_MAX)throw std::runtime_error("integer range");
    return uint32_t(n);
}
RioTaskState task_state(const std::string& v) {
    if(v=="running")return RIO_TASK_RUNNING;if(v=="paused")return RIO_TASK_PAUSED;
    if(v=="queued"||v=="waiting")return RIO_TASK_WAITING;
    if(v=="completed")return RIO_TASK_DONE;if(v=="cancelled")return RIO_TASK_CANCELLED;
    if(v=="failed")return RIO_TASK_FAILED;throw std::runtime_error("unknown task state");
}
RioTaskKind task_kind(const std::string& v){
    if(v=="files"||v=="generate"||v=="hash")return RIO_KIND_FILE;
    if(v=="code")return RIO_KIND_CODE;if(v=="document")return RIO_KIND_PDF;
    return RIO_KIND_GENERAL;
}
struct ProposalWire { RioApproval model{};std::string digest; };
struct Snap {
    uint32_t epoch=0,seq=0;
    std::vector<RioTask> tasks;
    std::vector<RioAttachment> attachments;
    json watch;std::optional<ProposalWire> proposal;
};
json parse_snapshot_json(const std::string& raw){
    // JSON's ordinary last-key-wins parser must not silently reinterpret an
    // authenticated proposal or task scope. Track decoded keys per object so
    // escaped aliases of the same key are rejected as well.
    std::vector<std::set<std::string>> keys;
    return json::parse(raw,[&](int,json::parse_event_t event,json& value){
        if(event==json::parse_event_t::object_start)keys.emplace_back();
        else if(event==json::parse_event_t::object_end)keys.pop_back();
        else if(event==json::parse_event_t::key){
            if(keys.empty()||!keys.back().insert(value.get<std::string>()).second)throw std::runtime_error("duplicate snapshot key");
        }
        return true;
    });
}
Snap decode(const json& j){
    Snap s; s.epoch=u32(j.at("session_epoch"));s.seq=u32(j.at("seq"));
    if(!s.epoch||!s.seq||j.at("service")!="online")throw std::runtime_error("not online");
    const auto& tasks=j.at("tasks");const auto& attachments=j.at("attachments");
    if(!tasks.is_array()||tasks.size()>RIO_MAX_TASKS||!attachments.is_array()||attachments.size()>20)throw std::runtime_error("snapshot bounds");
    for(const auto& t:tasks){
        RioTask k{};k.id=u32(t.at("id"));if(!k.id)throw std::runtime_error("invalid task ID");
        k.kind=task_kind(t.at("kind").get<std::string>()); k.state=task_state(t.at("state").get<std::string>());
        k.progress=t.at("progress").get<int>();if(k.progress<-1||k.progress>100)throw std::runtime_error("progress bounds");
        if(!text_field(k.title,t.at("title"))||!text_field(k.subtitle,t.at("subtitle")))throw std::runtime_error("task text bounds");
        auto shots=u32(t.at("shots")),files=u32(t.at("files"));if(shots>255||files>255)throw std::runtime_error("attachment count");
        k.shots=uint8_t(shots);k.files=uint8_t(files);k.can_resume=t.at("can_resume").get<bool>();k.can_stop=t.at("can_stop").get<bool>();
        if(t.contains("outcome_unconfirmed"))k.outcome_unconfirmed=t.at("outcome_unconfirmed").get<bool>();
        if(k.outcome_unconfirmed&&(k.state!=RIO_TASK_FAILED||k.can_resume||k.can_stop))throw std::runtime_error("invalid unconfirmed task state");
        for(auto& prior:s.tasks)if(prior.id==k.id)throw std::runtime_error("duplicate task ID");
        s.tasks.push_back(k);
    }
    for(const auto& a:attachments){
        RioAttachment k{};k.id=u32(a.at("id"));k.task_id=u32(a.at("task_id"));k.is_image=a.at("is_image").get<bool>();
        k.size_bytes=a.contains("size")?u32(a.at("size")):0; if(a.contains("mime")&&!text_field(k.mime,a.at("mime")))throw std::runtime_error("attachment MIME bounds");
        if(!k.id||!text_field(k.name,a.at("name")))throw std::runtime_error("attachment bounds");
        bool known=false;for(auto& t:s.tasks)if(t.id==k.task_id)known=true;
        if(!known)throw std::runtime_error("unknown attachment owner");
        for(auto& prior:s.attachments)if(prior.id==k.id)throw std::runtime_error("duplicate attachment ID");
        s.attachments.push_back(k);
    }
    if(j.contains("proposal")&&!j.at("proposal").is_null()){
        const auto& p=j.at("proposal");ProposalWire wire;
        wire.model.id=u32(p.at("id"));wire.model.expires_in_ms=u32(p.at("expires_in_ms"));
        if(u32(p.at("session_epoch"))!=s.epoch)throw std::runtime_error("proposal session mismatch");
        if(p.contains("task_id"))wire.model.task_id=u32(p.at("task_id"));
        if(wire.model.task_id&&!std::any_of(s.tasks.begin(),s.tasks.end(),[&](const RioTask& task){return task.id==wire.model.task_id;}))throw std::runtime_error("unknown proposal task");
        wire.digest=p.at("digest").get<std::string>();
        if(!wire.model.id||!wire.model.expires_in_ms||wire.model.expires_in_ms>300000||wire.digest.size()!=64||wire.digest.find_first_not_of("0123456789abcdef")!=std::string::npos||p.at("state")!="pending"||
           !text_field(wire.model.action,p.at("action"))||!text_field(wire.model.scope,p.at("scope")))throw std::runtime_error("invalid proposal");
        if(p.contains("agent_step")){auto step=u32(p.at("agent_step"));if(step<1||step>2)throw std::runtime_error("invalid agent step");wire.model.agent_step=uint8_t(step);}
        s.proposal=wire;
    }
    return s;
}
}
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
    uint64_t requests=0;std::string nonce;uint32_t watch_seq=0,next_watch_id=0;
    std::map<std::string,uint32_t> notice_ids,track_ids;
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
#ifndef _WIN32
        if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("HTTP init failed");
#endif
        worker=std::thread([this]{run();});
        chat_worker=std::thread([this]{run_chat();});
        cancel_worker=std::thread([this]{run_chat_cancel();});
    }
    ~Impl(){
        {std::lock_guard lk(mutex);terminate=true;cancel_chat.store(true);events.clear();control_events.clear();weather_work.clear();doc_work.reset();}
        cv.notify_all();if(worker.joinable())worker.join();if(chat_worker.joinable())chat_worker.join();if(cancel_worker.joinable())cancel_worker.join();
#ifndef _WIN32
        curl_global_cleanup();
#endif
    }
    Reply request(const std::string& path,const json* data=nullptr,uint32_t epoch=0,long timeout=1500,bool chat_request=false){
#ifdef _WIN32
        // Only the same authenticated local endpoint is accepted. WinHTTP
        // never uses system proxies or follows redirects in this adapter.
        Reply r; auto widen=[](const std::string& v){return std::wstring(v.begin(),v.end());};
        struct Handle{HINTERNET h;~Handle(){if(h)WinHttpCloseHandle(h);}};
        Handle session{WinHttpOpen(L"RiOS Desktop/1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
        if(!session.h){r.transport_unavailable=true;return r;}
        WinHttpSetTimeouts(session.h,500,500,int(timeout),int(timeout));
        auto port=INTERNET_PORT(std::stoi(base.substr(std::string("http://127.0.0.1:").size())));
        Handle connection{WinHttpConnect(session.h,L"127.0.0.1",port,0)};
        auto widepath=widen(path);
        Handle request{connection.h?WinHttpOpenRequest(connection.h,data?L"POST":L"GET",widepath.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0):nullptr};
        if(!request.h){r.transport_unavailable=true;return r;}
        DWORD redirect=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&redirect,sizeof redirect))return r;
        std::string head="Authorization: Bearer "+token+"\r\nContent-Type: application/json\r\n";
        if(epoch)head+="X-RIO-Session: "+std::to_string(epoch)+"\r\n";
        auto h=widen(head);auto payload=data?data->dump():std::string{};
        if(chat_request&&cancel_chat.load())return r;
        if(!WinHttpSendRequest(request.h,h.c_str(),DWORD(h.size()),payload.empty()?WINHTTP_NO_REQUEST_DATA:payload.data(),DWORD(payload.size()),DWORD(payload.size()),0)||
           !WinHttpReceiveResponse(request.h,nullptr)){r.transport_unavailable=true;return r;}
        DWORD status=0,n=sizeof status;
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))return r;
        DWORD raw_size=0;WinHttpQueryHeaders(request.h,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&raw_size,WINHTTP_NO_HEADER_INDEX);
        if(raw_size&&raw_size<=32768){
          std::wstring raw(raw_size/sizeof(wchar_t),L'\0');
          if(WinHttpQueryHeaders(request.h,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,raw.data(),&raw_size,WINHTTP_NO_HEADER_INDEX)){
            std::string plain(raw.begin(),raw.end());size_t pos=0;
            while(pos<plain.size()){auto end=plain.find("\r\n",pos);if(end==std::string::npos)break;auto line=plain.substr(pos,end-pos+2);if(header_receive(line.data(),1,line.size(),&r)==0)return Reply{};pos=end+2;}
          }else return Reply{};
        } else return r;
        char buffer[16384];DWORD read=0;
        do{
          if(chat_request&&cancel_chat.load())return Reply{};
          if(!WinHttpReadData(request.h,buffer,sizeof buffer,&read)){r.transport_unavailable=true;return r;}
          if(read&&receive(buffer,1,read,&r.body)!=read)return Reply{};
        }while(read);
        if(!complete_body(r))return Reply{};
        r.status=status;return r;
#else
        Reply r; CURL* c=curl_easy_init();if(!c)return r;
        std::string auth="Authorization: Bearer "+token, url=base+path;
        curl_slist* headers=curl_slist_append(nullptr,auth.c_str());
        headers=curl_slist_append(headers,"Content-Type: application/json");
        std::string epoch_header="X-RIO-Session: "+std::to_string(epoch);if(epoch)headers=curl_slist_append(headers,epoch_header.c_str());
        curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers);
        curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(c,CURLOPT_WRITEDATA,&r.body);
        curl_easy_setopt(c,CURLOPT_HEADERFUNCTION,header_receive);curl_easy_setopt(c,CURLOPT_HEADERDATA,&r);
        curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,500L);curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,timeout);
        curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);
        curl_easy_setopt(c,CURLOPT_NOPROXY,"*");
        if(chat_request){
          curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
          curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,+[](void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t)->int{return static_cast<std::atomic<bool>*>(p)->load()?1:0;});
          curl_easy_setopt(c,CURLOPT_XFERINFODATA,&cancel_chat);
        } // Never route the private loopback token through a proxy.
        std::string body;
        if(data){body=data->dump();curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE,long(body.size()));}
        auto rc=curl_easy_perform(c);
        if(rc==CURLE_OK&&complete_body(r))curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&r.status);
        else r.transport_unavailable=rc==CURLE_COULDNT_CONNECT||rc==CURLE_OPERATION_TIMEDOUT||rc==CURLE_RECV_ERROR||rc==CURLE_SEND_ERROR;
        curl_slist_free_all(headers);curl_easy_cleanup(c);return r;
#endif
    }
    uint32_t watch_id(std::map<std::string,uint32_t>& ids,const std::string& key){
      if(key.empty()||key.size()>64)return 0;
      for(unsigned char c:key)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==':'))return 0;
      auto at=ids.find(key);if(at!=ids.end())return at->second;
      if(next_watch_id==UINT32_MAX)return 0;
      return ids[key]=++next_watch_id;
    }
    std::string remote_watch_id(const std::map<std::string,uint32_t>& ids,uint32_t id){
      for(const auto& p:ids)if(p.second==id)return p.first;return {};
    }
    void prune_watch_ids(const RioWatchServices& w){
      for(auto it=notice_ids.begin();it!=notice_ids.end();){bool visible=false;
        for(unsigned n=0;n<w.notification_count;++n)visible|=w.notifications[n].id==it->second;
        if(visible)++it;else it=notice_ids.erase(it);}
      for(auto it=track_ids.begin();it!=track_ids.end();){bool visible=w.music_selected_valid&&w.music_selected.id==it->second;
        for(unsigned n=0;n<w.playlist_count;++n)visible|=w.playlist[n].id==it->second;
        if(visible)++it;else it=track_ids.erase(it);}
    }
    RioWatchServices watch_data(const json& j){
      RioWatchServices w{};w.music_position_ms=-1;w.music_volume=255;
      auto status=[](const json& v){auto s=v.value("status",std::string());return s=="available"?RIO_DATA_AVAILABLE:s=="stale"?RIO_DATA_STALE:RIO_DATA_UNAVAILABLE;};
      auto field=[&](const json& f,const char* key){RioServiceNumber n{};if(!f.contains(key))return n;auto& v=f.at(key);n.status=status(v);
        if(n.status==RIO_DATA_AVAILABLE){if(v.at("value").is_boolean())n.value=v.at("value").get<bool>()?1:0;
          else if(v.at("value").is_number()){n.value=v.at("value").get<float>();if(!std::isfinite(n.value))n.status=RIO_DATA_UNAVAILABLE;}
          else n.status=RIO_DATA_UNAVAILABLE;}return n;};
      auto copy=[](auto& dest,const json& v){if(!v.is_string())return;const auto& t=v.get_ref<const std::string&>();
        if(t.find('\0')!=std::string::npos)return;
        rio_chat_text::copy(dest,sizeof dest,t.c_str(),true,true);};
      try{
        try{
          auto& u=j.at("agent_ui");RioAgentOverview a{};a.available=u.value("available",false);a.provider_ready=u.value("provider_ready",false);a.provider_calls=u32(u.at("provider_calls"));a.local_calls=u32(u.at("local_calls"));a.token_reports=u32(u.at("token_reports"));a.reported_tokens=u32(u.at("reported_tokens"));a.last_provider_ms=u32(u.at("last_provider_ms"));a.readonly_auto_count=u32(u.at("readonly_auto_count"));copy(a.model,u.at("model"));copy(a.voice,u.at("voice"));
          if(j.contains("_local_gateway_latency_ms")){a.gateway_latency_ms=u32(j.at("_local_gateway_latency_ms"));a.latency_valid=a.gateway_latency_ms<=600000;}
          auto& mem=u.at("memory");a.memory_available=mem.value("available",false);if(a.memory_available){a.memory_count=u32(mem.at("count"));for(auto& item:mem.at("items")){if(a.memory_rows>=RIO_AGENT_MEMORY_ROWS)break;auto&r=a.memory[a.memory_rows++];copy(r.key,item.at("key"));copy(r.kind,item.at("kind"));}}
          for(auto& item:u.at("schedules")){if(a.schedule_rows>=RIO_AGENT_SCHEDULE_ROWS)break;auto&r=a.schedules[a.schedule_rows++];copy(r.title,item.at("title"));copy(r.kind,item.at("kind"));r.enabled=item.at("enabled").get<bool>();r.due=item.at("due").get<int64_t>();}
          if(u.contains("quiet")){auto&q=u.at("quiet");int st=q.at("start_min").get<int>(),en=q.at("end_min").get<int>(),tz=q.at("utc_offset_min").get<int>();if(st>=0&&st<1440&&en>=0&&en<1440&&tz>=-840&&tz<=840){a.quiet_available=true;a.quiet_enabled=q.at("enabled").get<bool>();a.quiet_start=st;a.quiet_end=en;a.quiet_offset=tz;}}
          w.agent=a;
        }catch(const std::exception&){}
        const auto& weather=j.at("weather");w.weather.status=status(weather);
        if(weather.contains("location"))copy(w.weather.location,weather.at("location"));
        if(w.weather.status==RIO_DATA_AVAILABLE){auto& c=weather.at("current");w.weather.temperature_c=c.at("temperature_c").get<float>();w.weather.weather_code=c.at("weather_code").get<int16_t>();if(c.contains("description"))copy(w.weather.description,c.at("description"));}
        if(w.weather.status==RIO_DATA_AVAILABLE){try{
          if(weather.contains("utc_offset_minutes")&&weather.at("utc_offset_minutes").is_number_integer()){int n=weather.at("utc_offset_minutes").get<int>();if(n>=-840&&n<=840){w.weather.local_offset_minutes=int16_t(n);w.weather.offset_valid=true;}}
          if(weather.contains("hourly")&&weather.at("hourly").is_array())for(const auto& q:weather.at("hourly")){if(w.weather.hourly_count>=RIO_WEATHER_HOURS)break;RioWeatherHour h{};h.utc_seconds=q.at("time").get<int64_t>();h.temperature_c=q.at("temperature_c").get<float>();h.weather_code=q.at("weather_code").get<int16_t>();if(h.utc_seconds<1577836800LL||h.utc_seconds>4102444800LL||!std::isfinite(h.temperature_c)||h.temperature_c<-100||h.temperature_c>100||(w.weather.hourly_count&&h.utc_seconds<=w.weather.hourly[w.weather.hourly_count-1].utc_seconds))continue;w.weather.hourly[w.weather.hourly_count++]=h;}
          if(weather.contains("sunrise_at")&&weather.contains("sunset_at")){auto a=weather.at("sunrise_at").get<int64_t>(),b=weather.at("sunset_at").get<int64_t>();if(a>=1577836800LL&&b>a&&b<=4102444800LL){w.weather.sunrise_at=a;w.weather.sunset_at=b;}}
        }catch(const std::exception&){w.weather.hourly_count=0;w.weather.sunrise_at=w.weather.sunset_at=0;}}

        try{
         const auto& notice=j.at("notifications");w.notifications_status=status(notice);w.unread=uint16_t(std::min<uint32_t>(u32(notice.at("unread")),UINT16_MAX));
         for(const auto& item:notice.at("items")){
          if(w.notification_count>=RIO_MAX_NOTIFICATIONS)break;
          try{
           RioNotification n{};n.read=item.at("read").get<bool>();copy(n.app,item.at("app"));copy(n.title,item.at("title"));copy(n.body,item.at("body"));
           if(!n.title[0])continue;
           if(item.at("received_at").is_string())copy(n.received_at,item.at("received_at"));else if(item.at("received_at").is_number())copy(n.received_at,json(std::to_string(item.at("received_at").get<int64_t>())));
           const auto raw_id=item.at("id").get<std::string>();
           if(item.value("source",std::string())=="personal_reminder")(void)rio_offline_notice_key(raw_id.c_str(),n.offline_key);
           n.id=watch_id(notice_ids,raw_id);if(!n.id)continue;n.wake_identity=rio_notice_wake_identity(raw_id.c_str());
           bool duplicate=false;for(unsigned k=0;k<w.notification_count;++k)duplicate|=w.notifications[k].id==n.id;
           if(!duplicate)w.notifications[w.notification_count++]=n;
          }catch(const std::exception&){}
         }
         unsigned unread=0;for(unsigned k=0;k<w.notification_count;++k)if(!w.notifications[k].read)++unread;
         if(unread>w.unread)throw std::runtime_error("invalid unread count");
        }catch(const std::exception&){w.notifications_status=RIO_DATA_UNAVAILABLE;w.unread=0;w.notification_count=0;std::memset(w.notifications,0,sizeof w.notifications);}
        try{
          RioOfflinePlan plan{};const auto& x=j.at("offline_cues");const auto& rows=x.at("items");
          bool ok=x.value("status",std::string())=="available"&&x.at("issued_at").is_number_integer()&&x.at("valid_until").is_number_integer()&&rows.is_array()&&rows.size()<=RIO_MAX_OFFLINE_CUES;
          if(ok){plan.issued_at=x.at("issued_at").get<int64_t>();plan.valid_until=x.at("valid_until").get<int64_t>();
            for(const auto& row:rows){const auto key=row.at("key").get<std::string>();
              if(key.size()!=32||key.find('\0')!=std::string::npos||!row.at("due_at").is_number_integer()){ok=false;break;}
              auto& cue=plan.items[plan.count++];std::memcpy(cue.key,key.c_str(),33);cue.due_at=row.at("due_at").get<int64_t>();
            }}
          plan.available=ok;if(rio_offline_plan_valid(&plan))w.offline_cues=plan;
        }catch(const std::exception&){}
        if(j.contains("calendar")){
          const auto& calendar=j.at("calendar");w.calendar_status=status(calendar);
          if(w.calendar_status==RIO_DATA_AVAILABLE)for(const auto& item:calendar.at("events")){
            if(w.calendar_count>=RIO_MAX_EVENTS)break;auto& ev=w.calendar[w.calendar_count++];
            copy(ev.title,item.at("title"));ev.starts_at=item.at("starts_at").get<int64_t>();ev.ends_at=item.at("ends_at").get<int64_t>();
          }
        }
        if(j.contains("phone")){
          try{const auto& p=j.at("phone");const auto& c=p.at("call");auto state=c.at("state").get<std::string>();
            w.phone.connected=p.at("connected").get<bool>();w.phone.pending=p.at("pending").get<bool>();w.phone.control=c.at("control").get<bool>();
            if(!rio_phone_state_parse(state.c_str(),&w.phone.state))throw std::runtime_error("phone state");
            if(!c.at("id").is_null()){auto target=c.at("id").get<std::string>();if(target.size()>64||target.find('\0')!=std::string::npos)throw std::runtime_error("phone ID");copy(w.phone.target_id,c.at("id"));}
            if(p.contains("link_state")||p.contains("lease_seconds")){
              auto link=p.at("link_state").get<std::string>();auto secs=u32(p.at("lease_seconds"));
              if(link.find('\0')!=std::string::npos||!rio_phone_link_parse(link.c_str(),&w.phone.link_state)||secs>900)throw std::runtime_error("phone lease");
              w.phone.lease_seconds=uint16_t(secs);
            }
            if(!rio_phone_status_valid(&w.phone))w.phone={};
          }catch(const std::exception&){w.phone={};}
        }
        if(j.contains("connectors")&&j.at("connectors").is_object()){
          const auto& cs=j.at("connectors");
          for(unsigned i=0;i<RIO_CONNECTOR_COUNT;++i){
            try{auto state=cs.at(rio_connector_key(i)).get<std::string>();
              if(state.find('\0')==std::string::npos)rio_connector_parse(state.c_str(),&w.connectors[i]);
            }catch(const std::exception&){} // Malformed optional status remains unknown.
          }
        }
        if(j.contains("skills")){
          try{const auto& v=j.at("skills");RioSkillsSummary skills{};
            auto state=v.at("state").get<std::string>();const auto& names=v.at("aliases");
            if(state.find('\0')!=std::string::npos||!rio_skills_state_parse(state.c_str(),&skills.state)||!names.is_array()||names.size()>RIO_MAX_SKILLS)throw std::runtime_error("skills");
            skills.truncated=v.at("truncated").get<bool>();
            for(const auto& item:names){auto alias=item.get<std::string>();if(alias.size()>24||alias.find('\0')!=std::string::npos||!rio_skill_alias_valid(alias.c_str()))throw std::runtime_error("skill alias");copy(skills.aliases[skills.count++],item);}
            if(rio_skills_valid(&skills))w.skills=skills;
          }catch(const std::exception&){w.skills={};}
        }
        if(j.contains("automations")){
          try{const auto& v=j.at("automations");RioAutomationSummary x{};
            if(v.at("status").get<std::string>()=="available"){
              auto schedules=u32(v.at("schedules")),hooks=u32(v.at("hooks")),pending=u32(v.at("pending"));
              auto next=v.at("next_in_s").is_null()?-1LL:int64_t(u32(v.at("next_in_s")));
              if(schedules>16||hooks>16||pending>128||next>INT32_MAX)throw std::runtime_error("automation summary");
              x.available=true;x.schedules=uint8_t(schedules);x.hooks=uint8_t(hooks);x.pending=uint8_t(pending);x.next_in_s=int32_t(next);
              if(rio_automation_valid(&x))w.automations=x;
            }
          }catch(const std::exception&){w.automations={};}
        }
        const auto& f=j.at("device").at("fields");w.battery_pct=field(f,"battery_pct");w.charging=field(f,"charging");
        w.accel_x_g=field(f,"accel_x_g");w.accel_y_g=field(f,"accel_y_g");w.accel_z_g=field(f,"accel_z_g");w.noise_dbfs=field(f,"noise_dbfs");
        const auto& music=j.at("music");w.music_status=status(music);w.music_playing=music.at("playing").get<bool>();
        auto vol=u32(music.at("volume"));if(vol<=100)w.music_volume=uint8_t(vol);
        auto track=[&](const json& item,RioTrack& t){t.id=watch_id(track_ids,item.at("id").get<std::string>());if(!t.id)return false;t.duration_ms=u32(item.at("duration_ms"));copy(t.title,item.at("title"));copy(t.artist,item.at("artist"));return true;};
        if(!music.at("selected").is_null())w.music_selected_valid=track(music.at("selected"),w.music_selected);
        for(auto& t:music.at("playlist")){if(w.playlist_count>=RIO_MAX_TRACKS)break;if(track(t,w.playlist[w.playlist_count]))++w.playlist_count;}
        if(music.at("position_ms").is_number_integer())w.music_position_ms=music.at("position_ms").get<int64_t>();
      }catch(const std::exception&){w=RioWatchServices{};w.music_position_ms=-1;w.music_volume=255;}
      return w;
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
      std::string remote=a==RIO_ACT_NOTIFICATION_READ?i.remote_watch_id(i.notice_ids,id):a==RIO_ACT_TRACK_SELECT?i.remote_watch_id(i.track_ids,id):"";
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
        i.notice_ids.clear();i.track_ids.clear();i.online=false;i.applied_epoch=i.applied_seq=0;return;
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
        i.applied_seq=0;i.watch_seq=0;i.notice_ids.clear();i.track_ids.clear();i.next_watch_id=0;i.last_watch=nullptr;i.watch_paused=false;i.proposal_id=0;i.proposal_digest.clear();
    }
    if(!i.watch_seq||s->watch!=i.last_watch){
      auto watch=i.watch_data(s->watch);
      i.watch_paused=false;
      try{i.watch_paused=s->watch.is_object()&&s->watch.contains("music")&&s->watch["music"].value("state",std::string())=="paused";}catch(const std::exception&){}
      if(i.watch_seq<UINT32_MAX){
       auto seq=++i.watch_seq;
       if(!rio_app_set_watch_services_scoped(i.local_epoch,seq,&watch)){
        // Do not keep actionable mappings for a snapshot that the app rejected.
        watch={};watch.music_position_ms=-1;watch.music_volume=255;i.watch_paused=false;
        rio_app_set_watch_services_scoped(i.local_epoch,seq,&watch);
       }
       i.prune_watch_ids(watch);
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
