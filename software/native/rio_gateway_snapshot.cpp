// Strict authenticated JSON decoder. Reject duplicate keys, non-integer or
// out-of-range numeric fields and invalid task/proposal/attachment identities.
#include "rio_gateway_snapshot.h"
#include "rio_task_wire.h"
#include <algorithm>
#include <set>
#include <stdexcept>
namespace rio_gateway_host_detail {
namespace {
int64_t bounded_integer(const json& v, int64_t lower, int64_t upper) {
    // nlohmann get<int>() accepts floats and narrows large integers. Never
    // allow a malformed authenticated numeric field to become a valid value.
    if (v.is_number_unsigned()) {
        const auto raw = v.get<uint64_t>();
        if (raw > uint64_t(upper) || (lower > 0 && raw < uint64_t(lower)))
            throw std::runtime_error("integer range");
        return int64_t(raw);
    }
    if (!v.is_number_integer()) throw std::runtime_error("invalid integer");
    const auto raw = v.get<int64_t>();
    if (raw < lower || raw > upper) throw std::runtime_error("integer range");
    return raw;
}
}
uint32_t u32(const json& v) {
    return uint32_t(bounded_integer(v, 0, UINT32_MAX));
}
static RioTaskState task_state(const std::string& v) {
    if(v=="running")return RIO_TASK_RUNNING;if(v=="paused")return RIO_TASK_PAUSED;
    if(v=="queued"||v=="waiting")return RIO_TASK_WAITING;
    if(v=="completed")return RIO_TASK_DONE;if(v=="cancelled")return RIO_TASK_CANCELLED;
    if(v=="failed")return RIO_TASK_FAILED;throw std::runtime_error("unknown task state");
}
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
        char kind[64]{};if(!text_field(kind,t.at("kind")))throw std::runtime_error("task kind bounds");
        k.kind=rio_task_wire::kind(kind); k.state=task_state(t.at("state").get<std::string>());
        k.progress=int(bounded_integer(t.at("progress"), -1, 100));
        if(!text_field(k.title,t.at("title"))||!k.title[0]||!text_field(k.subtitle,t.at("subtitle")))throw std::runtime_error("task text bounds");
        auto shots=u32(t.at("shots")),files=u32(t.at("files"));if(shots>255||files>255)throw std::runtime_error("attachment count");
        k.shots=uint8_t(shots);k.files=uint8_t(files);k.can_resume=t.at("can_resume").get<bool>();k.can_stop=t.at("can_stop").get<bool>();
        if(t.contains("outcome_unconfirmed"))k.outcome_unconfirmed=t.at("outcome_unconfirmed").get<bool>();
        if(k.outcome_unconfirmed&&(k.state!=RIO_TASK_FAILED||k.can_resume||k.can_stop))throw std::runtime_error("invalid unconfirmed task state");
        for(auto& prior:s.tasks)if(prior.id==k.id)throw std::runtime_error("duplicate task ID");
        s.tasks.push_back(k);
    }
    for(const auto& a:attachments){
        RioAttachment k{};k.id=u32(a.at("id"));k.task_id=u32(a.at("task_id"));k.is_image=a.at("is_image").get<bool>();
        k.size_bytes=a.contains("size")?u32(a.at("size")):0;
        if(k.size_bytes>8*1024*1024)throw std::runtime_error("attachment size bounds");
        if(a.contains("mime")&&!text_field(k.mime,a.at("mime")))throw std::runtime_error("attachment MIME bounds");
        if(!k.id||!text_field(k.name,a.at("name"))||!k.name[0])throw std::runtime_error("attachment bounds");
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
        if(!wire.model.id||wire.model.expires_in_ms>300000||wire.digest.size()!=64||wire.digest.find_first_not_of("0123456789abcdef")!=std::string::npos||p.at("state")!="pending"||
           !text_field(wire.model.action,p.at("action"))||!wire.model.action[0]||
           !text_field(wire.model.scope,p.at("scope"))||!wire.model.scope[0])throw std::runtime_error("invalid proposal");
        if(p.contains("agent_step")){auto step=u32(p.at("agent_step"));if(step<1||step>2)throw std::runtime_error("invalid agent step");wire.model.agent_step=uint8_t(step);}
        // A pending proposal rounded down to zero has expired for UI purposes.
        // Keep the authenticated task snapshot usable, just omit that approval.
        if(wire.model.expires_in_ms)s.proposal=wire;
    }
    return s;
}
}
