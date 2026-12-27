#include "rio_gateway_host.h"
#include "rio_doc_wire.h"
#include "rio_chat_text.h"
#include "rio_model_label.h"
#include <curl/curl.h>
#include <openssl/sha.h>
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
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>
using json=nlohmann::json;
using namespace std::chrono_literals;
namespace {
constexpr size_t MAX_RESPONSE=512*1024; // one 466×466 RGB565 document frame, bounded
struct Reply { long status=0; bool transport_unavailable=false; std::string body,width,height,sha,content_type,epoch,task,attachment,page,pages,zoom,x,y; };
size_t header_receive(char* p,size_t a,size_t b,void* ctx){
    auto n=a*b;auto& r=*static_cast<Reply*>(ctx);
    if(n>2048)return 0;
    std::string l(p,n);auto at=l.find(':');if(at==std::string::npos)return n;
    auto key=l.substr(0,at),v=l.substr(at+1);
    for(auto& c:key)c=char(std::tolower(static_cast<unsigned char>(c)));
    auto first=v.find_first_not_of(" \t\r\n"),last=v.find_last_not_of(" \t\r\n");
    v=first==std::string::npos?"":v.substr(first,last-first+1);
    if(key=="x-width")r.width=v;else if(key=="x-height")r.height=v;else if(key=="x-sha256")r.sha=v;else if(key=="content-type")r.content_type=v;else if(key=="x-rio-session")r.epoch=v;else if(key=="x-task-id")r.task=v;else if(key=="x-attachment-id")r.attachment=v;else if(key=="x-page")r.page=v;else if(key=="x-pages")r.pages=v;else if(key=="x-zoom")r.zoom=v;else if(key=="x-tile-x")r.x=v;else if(key=="x-tile-y")r.y=v;
    return n;
}
std::string sha256_hex(const std::string& s){
    unsigned char hash[SHA256_DIGEST_LENGTH];SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),hash);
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
        wire.model.id=u32(p.at("id"));wire.model.task_id=0;wire.model.expires_in_ms=u32(p.at("expires_in_ms"));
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
    struct Ack {uint32_t epoch,id,nonce;bool accepted;bool approval=false;};
    struct Preview {uint32_t epoch,task_id,attachment_id;uint16_t w,h;std::string pixels;};
    std::string base,token;std::mutex mutex;std::condition_variable cv;
    std::deque<Event> events;std::deque<Ack> acks;struct DocResponse {rio_doc_wire::Result result;std::string pixels;uint32_t remote;};std::optional<DocResponse> doc_response;std::optional<Preview> preview;std::optional<Snap> pending;Result result=Result::Waiting;
    uint64_t received=0,consumed=0;uint32_t applied_epoch=0,applied_seq=0,local_epoch=0,retained_epoch=0;
    uint64_t requests=0;std::string nonce;uint32_t watch_seq=0,next_watch_id=0;
    std::map<std::string,uint32_t> notice_ids,track_ids;
    json last_watch;bool watch_paused=false;uint32_t proposal_id=0;std::string proposal_digest;bool terminate=false,online=false;
    struct Chat {uint32_t remote_epoch,local_epoch,turn;std::string text,rid;bool profile=false;};
    struct ChatReply {uint32_t local_epoch,turn;bool ok;std::string text;std::string label;};
    struct ChatIdentity {uint32_t remote_epoch,local_epoch,turn;std::string rid;};
    std::optional<Chat> chat_work;std::optional<ChatReply> chat_reply;std::optional<ChatIdentity> current_chat;
    std::deque<ChatIdentity> cancel_work;
    bool chat_busy=false;uint64_t chat_done=0;std::atomic<bool> cancel_chat{false};
    std::thread worker,chat_worker,cancel_worker;
    Impl(std::string b,std::string t):base(std::move(b)),token(std::move(t)){
        if(!trusted_loopback(base)||token.size()<16||token.size()>512||token.find_first_of("\r\n")!=std::string::npos)throw std::invalid_argument("gateway requires loopback URL and configured token (16..512 bytes)");
        std::random_device rng; nonce=std::to_string(rng())+"-"+std::to_string(rng());
        if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("HTTP init failed");
        worker=std::thread([this]{run();});
        chat_worker=std::thread([this]{run_chat();});
        cancel_worker=std::thread([this]{run_chat_cancel();});
    }
    ~Impl(){
        {std::lock_guard lk(mutex);terminate=true;cancel_chat.store(true);events.clear();}
        cv.notify_all();if(worker.joinable())worker.join();if(chat_worker.joinable())chat_worker.join();if(cancel_worker.joinable())cancel_worker.join();curl_global_cleanup();
    }
    Reply request(const std::string& path,const json* data=nullptr,uint32_t epoch=0,long timeout=1500,bool chat_request=false){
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
        if(rc==CURLE_OK)curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&r.status);
        else r.transport_unavailable=rc==CURLE_COULDNT_CONNECT||rc==CURLE_OPERATION_TIMEDOUT||rc==CURLE_RECV_ERROR||rc==CURLE_SEND_ERROR;
        curl_slist_free_all(headers);curl_easy_cleanup(c);return r;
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
        const auto& weather=j.at("weather");w.weather.status=status(weather);
        if(weather.contains("location"))copy(w.weather.location,weather.at("location"));
        if(w.weather.status==RIO_DATA_AVAILABLE){auto& c=weather.at("current");w.weather.temperature_c=c.at("temperature_c").get<float>();w.weather.weather_code=c.at("weather_code").get<int16_t>();if(c.contains("description"))copy(w.weather.description,c.at("description"));}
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
           n.id=watch_id(notice_ids,raw_id);if(!n.id)continue;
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
       if(current_chat){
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
       (void)request("/v1/plan/cancel",&data,c.remote_epoch,2500);
      }
    }
    void run_chat(){
        for(;;){
            Chat c;
            {std::unique_lock lk(mutex);cv.wait(lk,[&]{return terminate||chat_work.has_value();});if(terminate)return;c=std::move(*chat_work);chat_work.reset();}
            json body={{"request_id",c.rid},{"conversation_id","watch-"+nonce+"-"+std::to_string(c.local_epoch)},{"message",c.text},{"session_epoch",c.remote_epoch}};
            auto r=cancel_chat.load()?Reply{}:request(c.profile?"/v1/watch/profile":"/v1/plan",&body,c.remote_epoch,24000,true);
            ChatReply result{c.local_epoch,c.turn,false,"Model unavailable"};
            try{auto j=json::parse(r.body);
                if(r.status==200&&j.at("ok").get<bool>()&&j.at("text").is_string()){
                    result.ok=true;result.text=j.at("text").get<std::string>();
                    auto engine=j.value("engine",std::string()),provider=j.value("model_provider",std::string());result.label=rio_model_label(engine.c_str(),provider.c_str());
                }else if(j.value("error",std::string())=="provider_offline")result.text="Model not configured";
            }catch(const std::exception&){}
            {std::lock_guard lk(mutex);chat_reply=std::move(result);chat_busy=false;++chat_done;}
            cv.notify_all();
        }
    }
    void run(){
        for(;;){
            std::deque<Event> batch;uint64_t cycle_chat_done;
            { std::unique_lock lk(mutex); if(terminate)return;batch.swap(events);cycle_chat_done=chat_done; }
            for(auto& e:batch){
                if(e.action==RIO_ACT_DOCUMENT_REQUEST){
                  DocResponse d{};d.result.request=e.document;d.remote=e.remote_epoch;char path[192],body[180];
                  if(rio_doc_wire::request_path(e.document,e.request_id.c_str(),path,sizeof path,body,sizeof body)){
                    json payload;const json* p=nullptr;if(body[0]){payload=json::parse(body);p=&payload;}
                    auto r=request(path,p,e.remote_epoch,35000);
                    if(r.status==200){
                      if(e.document.op==RIO_DOC_PAGE){
                        rio_doc_wire::FrameHeaders h{r.epoch.c_str(),r.task.c_str(),r.attachment.c_str(),r.page.c_str(),r.pages.c_str(),r.zoom.c_str(),r.x.c_str(),r.y.c_str(),r.width.c_str(),r.height.c_str(),r.sha.c_str()};
                        d.result.ok=rio_doc_wire::frame(d.result,h,e.remote_epoch,r.body.size(),r.content_type.rfind("application/octet-stream",0)==0&&sha256_hex(r.body)==r.sha);
                        if(d.result.ok)d.pixels=std::move(r.body);
                      }else if(r.content_type.rfind("application/json",0)==0)d.result.ok=rio_doc_wire::decode(d.result,r.body.data(),r.body.size(),e.remote_epoch);
                    }
                  }
                  {std::lock_guard lk(mutex);doc_response=std::move(d);}
                  continue;
                }
                if(e.action==RIO_ACT_APPROVE||e.action==RIO_ACT_REJECT){
                  json body={{"request_id",e.request_id},{"session_epoch",e.remote_epoch},{"digest",e.proposal_digest},{"decision",e.action==RIO_ACT_APPROVE?"approve":"reject"}};
                  auto r=request("/v1/proposals/"+std::to_string(e.id)+"/decision",&body,e.remote_epoch);
                  bool accepted=false;try{auto j=json::parse(r.body);accepted=r.status==200&&j.at("ok").get<bool>()&&u32(j.at("proposal").at("id"))==e.id;}catch(const std::exception&){}
                  {std::lock_guard lk(mutex);acks.push_back({e.local_epoch,e.id,0,accepted,true});}
                  continue;
                }
                if(e.action==RIO_ACT_APP_ACTION&&e.id==((uint32_t(RIO_APP_WEATHER)<<16)|1)){
                  json data=json::object();(void)request("/v1/watch/weather/refresh",&data,e.remote_epoch,15000);continue;
                }
                if((e.action==RIO_ACT_PHONE_ANSWER||e.action==RIO_ACT_PHONE_HANGUP)&&!e.watch_id.empty()){
                  json data={{"request_id",e.request_id},{"action",e.action==RIO_ACT_PHONE_ANSWER?"call.answer":"call.hangup"},{"target_id",e.watch_id},{"value",nullptr}};
                  (void)request("/v1/phone/watch/request",&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_NOTIFICATION_READ&&!e.watch_id.empty()){
                  json data={{"id",e.watch_id}};(void)request("/v1/watch/notifications/read",&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_TRACK_SELECT||e.action==RIO_ACT_PLAY_PAUSE||e.action==RIO_ACT_TRACK_NEXT||e.action==RIO_ACT_TRACK_PREV||e.action==RIO_ACT_VOLUME_UP||e.action==RIO_ACT_VOLUME_DOWN){
                  json data;
                  if(e.action==RIO_ACT_TRACK_SELECT){if(e.watch_id.empty())continue;data={{"action","select"},{"id",e.watch_id}};}
                  else if(e.action==RIO_ACT_PLAY_PAUSE)data={{"action",e.playing?"pause":e.paused?"resume":"play"}};
                  else if(e.action==RIO_ACT_TRACK_NEXT)data={{"action","next"}};
                  else if(e.action==RIO_ACT_TRACK_PREV)data={{"action","previous"}};
                  else data={{"action","volume"},{"volume",e.volume}};
                  (void)request("/v1/watch/music/control",&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_OPEN_ATTACHMENT&&e.task_id&&e.id){
                    auto r=request("/v1/tasks/"+std::to_string(e.task_id)+"/attachments/"+std::to_string(e.id)+"/preview",nullptr,e.remote_epoch);
                    try{
                        auto w=std::stoul(r.width),h=std::stoul(r.height);
                        if(r.status==200&&w&&h&&w<=160&&h<=160&&r.body.size()==w*h*2&&r.sha==sha256_hex(r.body)){
                            std::lock_guard lk(mutex);preview=Preview{e.local_epoch,e.task_id,e.id,uint16_t(w),uint16_t(h),std::move(r.body)};
                        }
                    }catch(const std::exception&){}
                    continue;
                }
                const char* cmd=e.action==RIO_ACT_CONTINUE?"resume":e.action==RIO_ACT_STOP?"cancel":nullptr;
                if(!cmd||!e.id)continue;
                json body={{"request_id",e.request_id},{"action",cmd},{"task_id",e.id},{"session_epoch",e.remote_epoch}};
                auto r=request("/v1/actions",&body);
                bool accepted=false;try{auto ack=json::parse(r.body);accepted=(r.status==200&&ack.at("ok").get<bool>()&&u32(ack.at("task_id"))==e.id);}catch(const std::exception&){}
                {std::lock_guard lk(mutex);acks.push_back({e.local_epoch,e.id,e.nonce,accepted});}
            }
            auto r=request("/v1/snapshot");
            std::optional<Snap> next; if(r.status==200)try{next=decode(json::parse(r.body));}catch(const std::exception&){}
            if(next){auto w=request("/v1/watch/snapshot",nullptr,next->epoch);
                if(w.status==200)try{next->watch=json::parse(w.body);}catch(const std::exception&){}}

            {std::lock_guard lk(mutex);pending=std::move(next);result=pending?Result::Online:r.transport_unavailable?Result::TransportLost:Result::Offline;received++;}
            cv.notify_all();
            std::unique_lock lk(mutex);cv.wait_for(lk,250ms,[&]{return terminate||!events.empty()||chat_done!=cycle_chat_done;});if(terminate)return;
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
      if(!i.online||i.result!=Impl::Result::Online||i.events.size()>=12){rio_documents_error(&q,"Watch link busy");return;}
      Impl::Event e{};e.action=a;e.id=id;e.remote_epoch=i.applied_epoch;e.local_epoch=i.local_epoch;e.request_id=i.nonce+"-doc-"+std::to_string(++i.requests);e.document=q;
      i.events.push_back(std::move(e));i.cv.notify_all();return;
    }
    if(a==RIO_ACT_STOP&&!id){i.stop_chat();return;}
    if(a==RIO_ACT_TALK_START||a==RIO_ACT_TALK_END){auto turn=rio_app_conversation_id();if(turn){rio_app_conversation_feedback(i.local_epoch,turn,RIO_IDLE,"Microphone not connected","",false);rio_app_end_conversation_scoped(i.local_epoch,turn);}return;}
    if(a==RIO_ACT_APPROVE||a==RIO_ACT_REJECT){
      std::lock_guard lk(i.mutex);
      if(!id||id!=i.proposal_id||i.proposal_digest.empty()||i.result!=Impl::Result::Online||i.events.size()>=12){rio_app_approval_result(i.local_epoch,id,false);return;}
      Impl::Event e{a,id,i.applied_epoch,i.local_epoch,0,0,i.nonce+"-decision-"+std::to_string(++i.requests)};
      e.proposal_digest=i.proposal_digest;i.events.push_back(std::move(e));i.cv.notify_all();return;
    }
    const bool service_action=(a==RIO_ACT_APP_ACTION&&id==((uint32_t(RIO_APP_WEATHER)<<16)|1))||a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP||a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT||a==RIO_ACT_PLAY_PAUSE||a==RIO_ACT_TRACK_NEXT||a==RIO_ACT_TRACK_PREV||a==RIO_ACT_VOLUME_UP||a==RIO_ACT_VOLUME_DOWN;
    if(!service_action&&(a!=RIO_ACT_CONTINUE&&a!=RIO_ACT_STOP&&a!=RIO_ACT_OPEN_ATTACHMENT||!id))return;
    std::lock_guard lk(i.mutex);
    if(i.result!=Impl::Result::Online||i.events.size()>=12)return;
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
      i.events.push_back({a,id,i.applied_epoch,i.local_epoch,0,0,i.nonce+"-"+std::to_string(++i.requests),remote,volume,model->watch_services.music_playing,i.watch_paused});i.cv.notify_all();return;
    }
    auto nonce=a==RIO_ACT_OPEN_ATTACHMENT?0:rio_app_pending_request_id(id);
    if(a!=RIO_ACT_OPEN_ATTACHMENT&&!nonce)return;
    uint32_t task_id=a==RIO_ACT_OPEN_ATTACHMENT?rio_app_model()->selected_task:id;
    if(!task_id)return;
    i.events.push_back({a,id,i.applied_epoch,i.local_epoch,nonce,task_id,i.nonce+"-"+std::to_string(++i.requests)});i.cv.notify_all();
}
void RioGatewayHost::pump(){
    auto& i=*impl_;
    std::optional<Snap> s;Impl::Result result;std::deque<Impl::Ack> acks;std::optional<Impl::Preview> preview;std::optional<Impl::ChatReply> chat;std::optional<Impl::DocResponse> document;
    {std::lock_guard lk(i.mutex);if(i.received==i.consumed&&!i.chat_reply&&!i.doc_response)return;i.consumed=i.received;result=i.result;s=i.pending;acks.swap(i.acks);preview.swap(i.preview);chat.swap(i.chat_reply);document.swap(i.doc_response);}
    if(result!=Impl::Result::Online||!s){
        i.stop_chat();
        const bool transport=result==Impl::Result::TransportLost;
        if(i.online){
          if(transport){i.retained_epoch=i.applied_epoch;rio_app_set_service_session_transport(nullptr,nullptr,false,i.local_epoch);}
          else{rio_app_set_service_session(nullptr,nullptr,false,i.local_epoch);i.retained_epoch=0;}
        }
        if(!transport){i.retained_epoch=0;rio_app_clear_offline_cues();}
        {std::lock_guard lk(i.mutex);i.events.clear();}
        i.notice_ids.clear();i.track_ids.clear();i.online=false;i.applied_epoch=i.applied_seq=0;return;
    }
    if(chat&&i.online&&s->epoch==i.applied_epoch&&chat->local_epoch==i.local_epoch){
        // The shared UI helper validates UTF-8 and visibly marks shortened
        // replies; do not silently byte-truncate before handing it the text.
        rio_app_chat_reply_scoped(i.local_epoch,chat->turn,chat->ok,chat->text.c_str(),
            chat->ok?(chat->label.empty()?"RIO":chat->label.c_str()):chat->text.c_str());
        {std::lock_guard lk(i.mutex);if(i.current_chat&&i.current_chat->local_epoch==chat->local_epoch&&i.current_chat->turn==chat->turn)i.current_chat.reset();}
    }
    for(auto& a:acks) if(a.epoch==i.local_epoch&&i.online){if(a.approval)rio_app_approval_result(a.epoch,a.id,a.accepted);else rio_app_task_action_result(a.epoch,a.id,a.nonce,a.accepted);}
    if(preview&&i.online&&s->epoch==i.applied_epoch&&preview->epoch==i.local_epoch){
      rio_app_set_preview_rgb565(preview->epoch,preview->task_id,preview->attachment_id,preview->w,preview->h,
        reinterpret_cast<const uint8_t*>(preview->pixels.data()),uint32_t(preview->pixels.size()));
    }
    if(!i.online||s->epoch!=i.applied_epoch){
        i.stop_chat();
        {std::lock_guard lk(i.mutex);i.events.clear();}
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
    if(!s->proposal){if(i.proposal_id)rio_app_revoke_approval_scoped(i.local_epoch,i.proposal_id);i.proposal_id=0;i.proposal_digest.clear();}
    else if(s->proposal->model.id!=i.proposal_id){
      if(i.proposal_id)rio_app_revoke_approval_scoped(i.local_epoch,i.proposal_id);
      if(rio_app_set_approval_scoped(i.local_epoch,&s->proposal->model)){i.proposal_id=s->proposal->model.id;i.proposal_digest=s->proposal->digest;}
    }
    if(document&&i.online&&s->epoch==i.applied_epoch&&document->remote==i.applied_epoch&&document->result.request.epoch==i.local_epoch)
      rio_doc_wire::apply(document->result,reinterpret_cast<const uint8_t*>(document->pixels.data()));
    if(s->epoch==i.applied_epoch&&s->seq<=i.applied_seq)return;
    if(!rio_app_replace_tasks_scoped(i.local_epoch,s->seq,s->tasks.data(),uint8_t(s->tasks.size()))||!rio_app_set_attachments_scoped(i.local_epoch,s->seq,s->attachments.data(),uint8_t(s->attachments.size()))){
        rio_app_set_service_session(nullptr,nullptr,false,i.local_epoch);i.online=false;return;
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
     i.cancel_chat.store(false);i.chat_busy=true;i.chat_work=Impl::Chat{i.applied_epoch,i.local_epoch,turn,std::move(text),i.nonce+"-chat-"+std::to_string(++i.requests)};
     i.chat_work->profile=rio_app_model()->profile_busy;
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
