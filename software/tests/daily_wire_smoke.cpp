#include "../device/rtos/firmware/rio_wire.h"
#include <cstdio>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
 const char* base=R"({"weather":{"status":"unavailable"},"notifications":{"status":"available","unread":0,"items":[]},"device":{"fields":{}},"music":{"status":"unavailable","playing":false,"state":"unavailable","volume":50,"selected":null,"playlist":[],"position_ms":null}})";
 const char* agenda=R"(,"calendar":{"status":"available","events":[{"id":"one","title":"Owner event","starts_at":1798280700,"ends_at":1798281000}]})";
 std::string s(base);s.pop_back();s+=agenda;s+="}";
 rio_wire::Watch w{};rio_wire::IdMap ids{};rio_wire::Parser p(s.data(),s.size());CHECK(p.watch(w,ids));CHECK(w.model.calendar_status==RIO_DATA_AVAILABLE&&w.model.calendar_count==1);CHECK(!std::strcmp(w.model.calendar[0].title,"Owner event"));
 auto bad=s;auto off=bad.find("1798281000");CHECK(off!=std::string::npos);bad.replace(off,10,"1798280600");rio_wire::Parser b(bad.data(),bad.size());CHECK(!b.watch(w,ids));
 rio_wire::Parser legacy(base,std::strlen(base));CHECK(legacy.watch(w,ids));CHECK(w.model.calendar_status==RIO_DATA_UNAVAILABLE&&w.model.calendar_count==0);
 const char* reply=R"({"ok":true,"text":"Hello\nRIO \u4f60\u597d"})";rio_wire::Parser cp(reply,strlen(reply));bool ok=false;char text[128]{},error[64]{};
 CHECK(cp.chat_reply(ok,text,sizeof text,error,sizeof error)&&ok&&!strcmp(text,"Hello RIO 你好"));
 const char* model=R"({"ok":true,"text":"hello","engine":"pi","model_provider":"openai-codex"})";char label[64]{};rio_wire::Parser ml(model,strlen(model));
 CHECK(ml.chat_reply(ok,text,sizeof text,error,sizeof error,label,sizeof label)&&ok&&!strcmp(label,"Pi / ChatGPT"));
 const char* model2=R"({"ok":true,"text":"hello","engine":"pi","model_provider":"deepseek"})";rio_wire::Parser ml2(model2,strlen(model2));
 CHECK(ml2.chat_reply(ok,text,sizeof text,error,sizeof error,label,sizeof label)&&ok&&!strcmp(label,"Pi / DeepSeek"));
 const char* failure=R"({"ok":false,"error":"provider_offline"})";rio_wire::Parser fp(failure,strlen(failure));
 CHECK(fp.chat_reply(ok,text,sizeof text,error,sizeof error)&&!ok&&!strcmp(error,"provider_offline"));
 std::string long_reply="{\"ok\":true,\"text\":\""+std::string(260,'a')+"\"}";rio_wire::Parser lp(long_reply.data(),long_reply.size());
 CHECK(lp.chat_reply(ok,text,sizeof text,error,sizeof error)&&ok&&strlen(text)==127&&std::string(text).substr(124)=="...");
 // Raw multibyte input crossing a byte cap must never produce partial UTF-8.
 auto parse_chat=[&](const std::string& value){std::string j="{\"ok\":true,\"text\":\""+value+"\"}";rio_wire::Parser p(j.data(),j.size());return p.chat_reply(ok,text,sizeof text,error,sizeof error);};
 CHECK(parse_chat(std::string(126,'a')+"中文")&&std::string(text)==std::string(124,'a')+"...");
 CHECK(parse_chat(std::string(120,'a')+"中文")&&std::string(text)==std::string(120,'a')+"中文");
 CHECK(parse_chat(std::string(123,'a')+"\\u4e2d\\u6587")&&std::string(text)==std::string(123,'a')+"...");
 CHECK(parse_chat("a\\ud83d\\ude00b")&&std::string(text)=="a😀b");
 CHECK(!parse_chat(std::string(300,'a')+std::string("\xc0\x80",2)));
 CHECK(!parse_chat(std::string(300,'a')+"\\ud800"));
 CHECK(!parse_chat(std::string("bad\xe4\x80",5)));
 // Thousands of unique notifications cannot permanently exhaust a watch
 // session. IDs are never recycled and hot track IDs survive eviction.
 rio_wire::IdMap rolling{};auto hot=rolling.lookup("music-current",true);auto old=rolling.lookup("first",false);
 CHECK(hot&&old&&hot!=old);
 for(unsigned i=0;i<1000;++i){auto id=rolling.lookup(("notice-"+std::to_string(i)).c_str(),false);CHECK(id>old&&rolling.get(id)&&rolling.lookup("music-current",true)==hot);}
 CHECK(!rolling.get(old)&&rolling.get(hot));auto replacement=rolling.lookup("first",false);CHECK(replacement>old&&replacement!=hot);
 CHECK(rolling.lookup("first",true)>replacement);
 std::string snap=base;auto marker=snap.find("\"unread\":0,\"items\":[]");
 CHECK(marker!=std::string::npos);
 const auto empty=std::string("\"unread\":0,\"items\":[]");
 for(unsigned i=0;i<256;++i){
  auto payload=snap;payload.replace(marker,empty.size(),"\"unread\":1,\"items\":[{\"id\":\"new-"+std::to_string(i)+"\",\"read\":false,\"app\":\"test\",\"title\":\"通知\",\"body\":\"\",\"received_at\":1704067200}]");
  rio_wire::Parser n(payload.data(),payload.size());CHECK(n.watch(w,rolling)&&w.model.notification_count==1&&w.model.notifications[0].id>replacement);
 }
 // Exhausting the uint32 identifier space fails the row, not the complete watch snapshot.
 rolling.next_id=UINT32_MAX;auto payload=snap;payload.replace(marker,empty.size(),"\"unread\":1,\"items\":[{\"id\":\"unmappable-new\",\"read\":false,\"app\":\"test\",\"title\":\"通知\",\"body\":\"\",\"received_at\":1704067200}]");
 rio_wire::Parser exhausted(payload.data(),payload.size());CHECK(exhausted.watch(w,rolling)&&w.model.notification_count==0&&w.model.notifications_status==RIO_DATA_AVAILABLE);
 std::puts("PASS MCU wire decoder agenda, UTF-8 whole-string validation/truncation, 1000-ID eviction + 256 watch snapshots, provider errors, invalid time rejection");return 0;
}
