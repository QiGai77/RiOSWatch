// Android data fixture, native bounded parser/authorization only, no actual calls.
#include "../device/rtos/firmware/rio_wire.h"
#include <cassert>
#include <string>
using rio_wire::Parser;using rio_wire::IdMap;using rio_wire::Watch;
int main(){
 const std::string base=R"({"weather":{"status":"unavailable"},"notifications":{"status":"available","unread":0,"items":[]},"device":{"fields":{}},"music":{"status":"unavailable","playing":false,"state":"unavailable","volume":0,"selected":null,"playlist":[],"position_ms":null})";
 auto test=[&](const std::string& p){auto raw=base+p+"}";IdMap keys{};Watch w{};Parser parser(raw.c_str(),raw.size());assert(parser.watch(w,keys));return w.model.phone;};
 auto incoming=test(R"(,"phone":{"connected":true,"pending":false,"call":{"state":"ringing","control":true,"id":"real-call-fixture"}})");
 assert(rio_phone_can_answer(&incoming)&&!rio_phone_can_hangup(&incoming));
 auto pending=test(R"(,"phone":{"connected":true,"pending":true,"call":{"state":"ringing","control":true,"id":"call-fixture"}})");
 assert(pending.connected&&pending.pending&&!rio_phone_can_answer(&pending));
 auto active=test(R"(,"phone":{"connected":true,"pending":false,"call":{"state":"active","control":true,"id":"call-2"}})");
 assert(!rio_phone_can_answer(&active)&&rio_phone_can_hangup(&active));
 auto read_only=test(R"(,"phone":{"connected":true,"pending":false,"call":{"state":"ringing","control":false,"id":"call-3"}})");
 assert(read_only.connected&&!rio_phone_can_answer(&read_only));
 auto bad=test(R"(,"phone":{"connected":true,"pending":false,"call":{"state":"ringing","control":true,"id":"bad/path"}})");
 assert(!bad.connected&&!rio_phone_can_answer(&bad));
 auto old=test("");assert(!old.connected&&!rio_phone_can_hangup(&old)&&old.link_state==RIO_PHONE_LINK_UNKNOWN);
 auto connector_test=[&](const std::string& p){auto raw=base+p+"}";IdMap keys{};Watch w{};Parser parser(raw.c_str(),raw.size());assert(parser.watch(w,keys));return w.model;};
 // Exact MCU watch parser maps a remote notice to a stable opaque wake
 // identity even when its short-lived local UI mapping is reallocated.
 auto notice_raw=base;const std::string empty=R"("unread":0,"items":[])";
 auto position=notice_raw.find(empty);assert(position!=std::string::npos);
 notice_raw.replace(position,empty.size(),R"("unread":1,"items":[{"id":"ph-fixture-a","source":"phone_notice","app":"Chat","title":"Deadline","body":"","received_at":"now","read":false}])");
 notice_raw+="}";IdMap map_a{},map_b{};Watch wa{},wb{};
 map_b.lookup("previous-other-id",false);
 Parser pa(notice_raw.c_str(),notice_raw.size()),pb(notice_raw.c_str(),notice_raw.size());
 assert(pa.watch(wa,map_a)&&pb.watch(wb,map_b)&&wa.model.notification_count==1&&wb.model.notification_count==1);
 assert(wa.model.notifications[0].id!=wb.model.notifications[0].id);
 assert(wa.model.notifications[0].wake_identity==wb.model.notifications[0].wake_identity&&wa.model.notifications[0].wake_identity==rio_notice_wake_identity("ph-fixture-a"));
 assert(rio_notice_wake_identity("ph-fixture-a")!=rio_notice_wake_identity("ph-fixture-b"));
 const auto cs=connector_test(R"(,"connectors":{"github":"verified","gmail":"unverified","calendar":"reauthorize_required","drive":"not_configured","mcp":"verified"})");
 assert(cs.connectors[0]==RIO_CONNECTOR_VERIFIED&&cs.connectors[1]==RIO_CONNECTOR_UNVERIFIED&&cs.connectors[2]==RIO_CONNECTOR_REAUTHORIZE&&cs.connectors[3]==RIO_CONNECTOR_NOT_CONFIGURED&&cs.connectors[4]==RIO_CONNECTOR_VERIFIED);
 const auto unsafe=connector_test(R"(,"connectors":{"github":"connected","gmail":true,"calendar":"unavailable","drive":"verified\u0000junk"})");
 assert(unsafe.connectors[0]==RIO_CONNECTOR_UNKNOWN&&unsafe.connectors[1]==RIO_CONNECTOR_UNKNOWN&&unsafe.connectors[2]==RIO_CONNECTOR_UNAVAILABLE&&unsafe.connectors[3]==RIO_CONNECTOR_UNKNOWN);
 const auto missing=connector_test("");for(auto state:missing.connectors)assert(state==RIO_CONNECTOR_UNKNOWN);
 const auto skill=connector_test(R"(,"skills":{"state":"configured","aliases":["pcb","docs_helper"],"truncated":true})");assert(skill.skills.state==RIO_SKILLS_CONFIGURED&&skill.skills.count==2&&skill.skills.truncated&&!strcmp(skill.skills.aliases[1],"docs_helper"));
 const auto bad_skill=connector_test(R"(,"skills":{"state":"configured","aliases":["../private"],"truncated":false})");assert(bad_skill.skills.state==RIO_SKILLS_UNKNOWN&&bad_skill.skills.count==0);
 const auto dup_skill=connector_test(R"(,"skills":{"state":"configured","aliases":["pcb","pcb"],"truncated":false})");assert(dup_skill.skills.state==RIO_SKILLS_UNKNOWN);
 assert(missing.skills.state==RIO_SKILLS_UNKNOWN);
 const auto automation=connector_test(R"(,"automations":{"status":"available","schedules":2,"hooks":1,"pending":3,"next_in_s":90})");assert(automation.automations.available&&automation.automations.schedules==2&&automation.automations.hooks==1&&automation.automations.pending==3&&automation.automations.next_in_s==90);
 const auto bad_auto=connector_test(R"(,"automations":{"status":"available","schedules":4294967297,"hooks":1,"pending":0,"next_in_s":1})");assert(!bad_auto.automations.available);
 const auto empty_auto=connector_test(R"(,"automations":{"status":"available","schedules":0,"hooks":0,"pending":0,"next_in_s":null})");assert(empty_auto.automations.available&&empty_auto.automations.next_in_s==-1);
 assert(!missing.automations.available);
 const auto cue=connector_test(R"(,"offline_cues":{"status":"available","issued_at":1798280640,"valid_until":1798280700,"items":[{"key":"0123456789abcdef0123456789abcdef","due_at":1798280642}]})");
 assert(cue.offline_cues.available&&cue.offline_cues.count==1&&rio_offline_plan_valid(&cue.offline_cues));
 const auto bad_cue=connector_test(R"(,"offline_cues":{"status":"available","issued_at":1798280640,"valid_until":1798302241,"items":[{"key":"0123456789abcdef0123456789abcdef","due_at":1798280642}]})");
 assert(!bad_cue.offline_cues.available);
 const auto dup_cue=connector_test(R"(,"offline_cues":{"status":"available","issued_at":1798280640,"valid_until":1798280700,"items":[{"key":"0123456789abcdef0123456789abcdef","due_at":1798280642},{"key":"0123456789abcdef0123456789abcdef","due_at":1798280643}]})");
 assert(!dup_cue.offline_cues.available);
 rio_offline::Cache cache;assert(cache.replace(cue.offline_cues,true,1798280640));assert(cache.count()==1);
 assert(!cache.tick(1000,true,1798280641,true,false));assert(cache.tick(1000,true,1798280642,true,false));
 assert(cache.count()==0&&cache.fired("0123456789abcdef0123456789abcdef"));
 assert(!cache.tick(1000,true,1798280643,true,false));
 assert(cache.replace(cue.offline_cues,true,1798280641)&&cache.count()==0); // fired revision cannot repeat
 // A temporarily unavailable plan clears pending authority, not the bounded
 // fired-key deduplication after the same authenticated transport recovers.
 assert(!cache.replace({},true,1798280641));assert(!cache.count());
 assert(cache.fired(cue.offline_cues.items[0].key));
 assert(cache.replace(cue.offline_cues,true,1798280641)&&cache.count()==0);
 assert(!cache.replace({},true,1798280641));
 assert(!cache.tick(uint32_t(RIO_OFFLINE_CUE_HORIZON*1000),true,1798280642,true,false));
 assert(!cache.fired(cue.offline_cues.items[0].key));
 cache.clear();assert(cache.replace(cue.offline_cues,true,1798280640));assert(!cache.tick(1000,true,1798280642,true,true));
 assert(!cache.fired("0123456789abcdef0123456789abcdef"));
 cache.clear();assert(cache.replace(cue.offline_cues,true,1798280640));assert(!cache.tick(60000,true,1798280642,true,false)); // monotonic lease expires despite frozen wall clock
 assert(!cache.count());assert(!cache.replace(cue.offline_cues,false,1798280640));
 char token[33]{};assert(rio_offline_notice_key("rio.personal.0123456789abcdef0123456789abcdef",token)&&!strcmp(token,"0123456789abcdef0123456789abcdef"));
 assert(!rio_offline_notice_key("rio.personal.task.0123456789abcdef0123456789abcdef",token));
 auto lease=test(R"(,"phone":{"connected":true,"pending":false,"link_state":"connected","lease_seconds":900,"call":{"state":"idle","control":false,"id":null}})");
 assert(lease.connected&&lease.link_state==RIO_PHONE_LINK_CONNECTED&&lease.lease_seconds==900);
 auto expired=test(R"(,"phone":{"connected":false,"pending":false,"link_state":"lease_expired","lease_seconds":0,"call":{"state":"unavailable","control":false,"id":null}})");
 assert(!expired.connected&&expired.link_state==RIO_PHONE_LINK_LEASE_EXPIRED&&!rio_phone_can_answer(&expired));
 auto bad_lease=test(R"(,"phone":{"connected":true,"pending":false,"link_state":"connected","lease_seconds":4294967297,"call":{"state":"ringing","control":true,"id":"valid-id"}})");
 assert(!bad_lease.connected&&!rio_phone_can_answer(&bad_lease));
 auto mismatch=test(R"(,"phone":{"connected":true,"pending":false,"link_state":"heartbeat_lost","lease_seconds":0,"call":{"state":"ringing","control":true,"id":"valid-id"}})");
 assert(!mismatch.connected&&!rio_phone_can_answer(&mismatch));
}
