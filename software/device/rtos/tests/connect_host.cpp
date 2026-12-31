#include "rio_connect_store.h"
#include <cassert>
#include <cstdio>
using namespace rio_connect;
static bool yes(const Store&){return true;}static bool no(const Store&){return false;}
int main(){
 Reassembly r;
 uint8_t a[]={1,1,0,0,'a'},b[]={1,2,0,1,'b'},c[]={1,3,0,0,'x'};
 assert(r.accept(a,sizeof a,0)==FrameResult::Partial);
 assert(r.accept(b,sizeof b,1)==FrameResult::Complete&&!strcmp(r.body,"ab"));
 assert(r.accept(a,sizeof a,2)==FrameResult::Partial);
 assert(r.accept(b,sizeof b,5002)==FrameResult::Invalid);
 assert(r.accept(c,sizeof c,5003)==FrameResult::Complete&&!strcmp(r.body,"x"));
 assert(r.accept(a,sizeof a,5004)==FrameResult::Partial);
 assert(r.accept(c,sizeof c,5005)==FrameResult::Invalid);
 assert(r.accept(a,sizeof a,0xfffffff0)==FrameResult::Partial);
 assert(r.accept(b,sizeof b,0x10)==FrameResult::Complete);
 assert(!text_valid("\xc0\x80",64)&&text_valid("中文",64));
 Store s;Item i{};strcpy(i.id,"12345678901234567890123456789012");strcpy(i.title,"a");i.kind=1;i.version=1;i.count=1;strcpy(i.lines[0],"x");
 assert(s.apply(i,yes)==StoreResult::Accepted);
 assert(s.apply(i,yes)==StoreResult::Replay);
 strcpy(i.title,"b");assert(s.apply(i,yes)==StoreResult::Conflict);
 i.version=2;i.deleted=true;assert(s.apply(i,no)==StoreResult::Error);
 assert(s.items[0].version==1);
 assert(s.apply(i,yes)==StoreResult::Accepted);
 i.version=1;assert(s.apply(i,yes)==StoreResult::Stale);
 assert(!s.visible(s.items[0],0));
 for(unsigned j=0;j<11;++j){i.version=1;i.deleted=false;snprintf(i.id,sizeof i.id,"%032x",j+1);assert(s.apply(i,yes)==StoreResult::Accepted);}
 i.version=1;snprintf(i.id,sizeof i.id,"%032x",99);assert(s.apply(i,yes)==StoreResult::Full);
 for(unsigned j=0;j<8;++j){auto* e=s.allocate_experiment();assert(e);snprintf(e->id,sizeof e->id,"%032x",j+100);e->received=true;assert(s.find_experiment(e->id)==e);}
 assert(!s.allocate_experiment()&&s.active()==&s.experiments[7]);
 assert(s.find_experiment("00000000000000000000000000000064")==&s.experiments[0]);
 puts("Connect framing, utf8 and versioned journal PASS");
}
