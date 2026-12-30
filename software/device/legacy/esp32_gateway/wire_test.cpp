#include "rio_wire.h"
#include <cassert>
#include <cstring>
#include <string>
#include <iostream>
static bool parse(const std::string& json,rio_wire::Snap& out){rio_wire::Parser p(json.data(),json.size());return p.snapshot(out);}
int main(){
 const std::string task=R"({"id":7,"kind":"computer","state":"queued","progress":-1,"title":"任务 \u4e2d\u6587","subtitle":"Waiting","shots":1,"files":0,"can_resume":false,"can_stop":true})";
 const auto make=[](const std::string& s){return "{\"session_epoch\":123,\"seq\":5,\"service\":\"online\",\"tasks\":["+s+"],\"attachments\":[],\"proposal\":null}";};
 rio_wire::Snap s{};assert(parse(make(task),s));assert(s.epoch==123&&s.seq==5&&s.count==1&&s.tasks[0].id==7&&s.tasks[0].progress==-1&&s.tasks[0].kind==RIO_KIND_COMPUTER);
 assert(std::string(s.tasks[0].title)=="任务 中文");
 assert(!parse(make(task+","+task),s)); // duplicate ID
 assert(!parse(make(task.substr(0,task.size()-1)),s));
 auto bad=task;bad.replace(bad.find("-1"),2,"101");assert(!parse(make(bad),s));
 bad=task;bad.insert(bad.find("\"id\""),"\"id\":7,");assert(!parse(make(bad),s));
 bad=task;bad.replace(bad.find("\\u4e2d"),6,"\\u0000");assert(!parse(make(bad),s));
 assert(!parse(std::string(rio_wire::MAX_BODY+1,' '),s));
 std::string ack=R"({"ok":true,"task_id":7,"state":"cancelled"})";
 rio_wire::Parser p(ack.data(),ack.size());assert(p.ack(7));
 rio_wire::Parser q(ack.data(),ack.size());assert(!q.ack(8));
 std::string with=make(task);with.replace(with.find("null"),4,R"({"id":8,"session_epoch":123,"action":"generate","scope":"Gateway output: x.txt; 4 blocks","state":"pending","digest":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","expires_in_ms":9000})");
 assert(parse(with,s)&&s.has_proposal&&s.proposal.id==8&&s.proposal.expires_in_ms==9000);
 auto wrong=with;wrong.replace(wrong.find("\"id\":8"),6,"\"id\":0");assert(!parse(wrong,s));
 wrong=with;wrong.replace(wrong.find("aaaaaaaa"),8,"zzzzzzzz");assert(!parse(wrong,s));
 std::string accepted=R"({"ok":true,"proposal":{"id":8,"session_epoch":123,"digest":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","state":"submitted"}})";
 rio_wire::Parser ap(accepted.data(),accepted.size());assert(ap.approval_ack(8,123,s.digest,true));
 rio_wire::Parser ap2(accepted.data(),accepted.size());assert(!ap2.approval_ack(8,124,s.digest,true));
 rio_wire::Parser ap3(accepted.data(),accepted.size());assert(!ap3.approval_ack(8,123,s.digest,false));
 std::cout<<"bounded wire decoder checks PASS\n";
}
