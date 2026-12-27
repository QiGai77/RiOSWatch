#include "rio_miniapp_core.h"
#include <cstring>
#include <memory>
namespace {
uint16_t u16(const uint8_t* p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
uint32_t u32(const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
void put16(uint8_t* p,uint16_t v){p[0]=v;p[1]=v>>8;}
void put32(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=v>>(i*8);}
bool equal(const uint8_t* a,const uint8_t* b,size_t n){uint8_t x=0;for(size_t i=0;i<n;i++)x|=a[i]^b[i];return x==0;}
bool id_ok(const uint8_t* p,size_t n){
 if(!n||n>24||!((p[0]>='a'&&p[0]<='z')||(p[0]>='0'&&p[0]<='9')))return false;
 for(size_t i=0;i<n;i++){auto c=p[i];if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return false;}return true;}
bool utf8(const uint8_t* p,size_t n,bool required){
 if(!n)return !required;bool visible=false;
 for(size_t i=0;i<n;){uint32_t cp=p[i++];unsigned more=0,min=0;
  if(cp<128){if(cp<32||cp==127)return false;if(cp!=' ')visible=true;continue;}
  if((cp&0xe0)==0xc0){cp&=31;more=1;min=128;}else if((cp&0xf0)==0xe0){cp&=15;more=2;min=2048;}else if((cp&0xf8)==0xf0){cp&=7;more=3;min=65536;}else return false;
  if(i+more>n)return false;while(more--){uint8_t b=p[i++];if((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&63);}
  if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||(cp>=0x80&&cp<=0x9f)||(cp>=0x200b&&cp<=0x200f)||(cp>=0x2028&&cp<=0x202e)||(cp>=0x2060&&cp<=0x206f)||cp==0xfeff)return false;
  visible=true;
 }return visible||!required;}
}
void RioMiniRegistry::reset(){cfg={};for(auto& r:rows)r={};offered={};count_=0;ready_=has_offer_=false;}
bool RioMiniRegistry::decode(const uint8_t* p,size_t n,RioMiniRecord& out)const{
 if(!p||n<8+14+32+8||n>RIO_MINI_PACKAGE_MAX||memcmp(p,"RAP1",4)||!cfg.hash||!cfg.verify)return false;
 const size_t pay=u16(p+4),sig=u16(p+6);if(pay<14||sig<8||sig>80||8+pay+32+sig!=n)return false;
 const uint8_t* v=p+8;uint8_t d[32];if(!cfg.hash(cfg.ctx,v,pay,d)||!equal(d,v+pay,32)||!cfg.verify(cfg.ctx,d,v+pay+32,sig))return false;
 if(v[0]!=1||v[3]!=0||v[1]<1||v[1]>3)return false;
 const auto kind=RioMiniKind(v[1]);uint32_t initial=u32(v+4);uint16_t id=u16(v+8),title=u16(v+10),body=u16(v+12);
 if(14u+id+title+body!=pay||id>24||title>48||body>160||!id_ok(v+14,id)||!utf8(v+14+id,title,true)||!utf8(v+14+id+title,body,false))return false;
 if(kind==RioMiniKind::Counter){if(v[2]!=1||initial>9999)return false;}
 else if(v[2]||initial)return false;
 if(kind==RioMiniKind::Card&&!body)return false;
 out={};out.manifest.kind=kind;out.manifest.permissions=v[2];out.manifest.initial=initial;
 memcpy(out.manifest.id,v+14,id);memcpy(out.manifest.title,v+14+id,title);memcpy(out.manifest.body,v+14+id+title,body);
 out.package_bytes=n;out.state=initial;memcpy(out.package,p,n);return true;
}
bool RioMiniRegistry::configure(const RioMiniConfig& c){
 reset();if(!c.hash||!c.verify||!c.load||!c.save_atomic)return false;cfg=c;
 auto db=std::unique_ptr<uint8_t[]>(new(std::nothrow) uint8_t[RIO_MINI_DB_MAX]);if(!db)return false;size_t n=0;
 if(!cfg.load(cfg.ctx,db.get(),RIO_MINI_DB_MAX,&n)||n>RIO_MINI_DB_MAX)return false;
 if(!n){ready_=true;return true;}
 if(n<8+32||memcmp(db.get(),"RDB1",4)||db[5]||db[6]||db[7]||db[4]>RIO_MINI_MAX)return false;
 uint8_t d[32];if(!cfg.hash(cfg.ctx,db.get(),n-32,d)||!equal(d,db.get()+n-32,32))return false;
 size_t pos=8;for(unsigned i=0;i<db[4];i++){
  if(pos+6>n-32)return false;size_t len=u16(db.get()+pos);uint32_t state=u32(db.get()+pos+2);pos+=6;
  if(pos+len>n-32||!decode(db.get()+pos,len,rows[i]))return false;
  for(unsigned j=0;j<i;j++)if(!strcmp(rows[j].manifest.id,rows[i].manifest.id))return false;
  if(rows[i].manifest.kind==RioMiniKind::Counter){if(state>9999)return false;rows[i].state=state;}else if(state)return false;
  pos+=len;
 }
 if(pos!=n-32)return false;count_=db[4];ready_=true;return true;
}
bool RioMiniRegistry::commit(const RioMiniRecord* data,uint8_t count){
 if(!ready_||count>RIO_MINI_MAX)return false;auto db=std::unique_ptr<uint8_t[]>(new(std::nothrow) uint8_t[RIO_MINI_DB_MAX]);if(!db)return false;
 memcpy(db.get(),"RDB1",4);db[4]=count;db[5]=db[6]=db[7]=0;size_t pos=8;
 for(unsigned i=0;i<count;i++){size_t len=data[i].package_bytes;if(!len||len>RIO_MINI_PACKAGE_MAX||pos+6+len+32>RIO_MINI_DB_MAX)return false;
  put16(db.get()+pos,len);put32(db.get()+pos+2,data[i].state);pos+=6;memcpy(db.get()+pos,data[i].package,len);pos+=len;}
 if(!cfg.hash(cfg.ctx,db.get(),pos,db.get()+pos)||!cfg.save_atomic(cfg.ctx,db.get(),pos+32))return false;
 for(unsigned i=0;i<count;i++)rows[i]=data[i];for(unsigned i=count;i<RIO_MINI_MAX;i++)rows[i]={};count_=count;return true;
}
bool RioMiniRegistry::stage(const uint8_t* raw,size_t n){reject();if(!ready_||!decode(raw,n,offered))return false;has_offer_=true;return true;}
bool RioMiniRegistry::install(){
 if(!ready_||!has_offer_)return false;unsigned at=count_;for(unsigned i=0;i<count_;i++)if(!strcmp(offered.manifest.id,rows[i].manifest.id))at=i;
 if(at>=RIO_MINI_MAX)return false;auto next=std::unique_ptr<RioMiniRecord[]>(new(std::nothrow) RioMiniRecord[RIO_MINI_MAX]);if(!next)return false;
 for(unsigned i=0;i<count_;i++)next[i]=rows[i];next[at]=offered;
 if(!commit(next.get(),uint8_t(at==count_?count_+1:count_)))return false;reject();return true;
}
bool RioMiniRegistry::remove(uint8_t at){
 if(!ready_||at>=count_)return false;auto next=std::unique_ptr<RioMiniRecord[]>(new(std::nothrow) RioMiniRecord[RIO_MINI_MAX]);if(!next)return false;
 for(unsigned i=0,j=0;i<count_;i++)if(i!=at)next[j++]=rows[i];return commit(next.get(),count_-1);
}
bool RioMiniRegistry::set_counter(uint8_t at,uint32_t value){
 if(!ready_||at>=count_||rows[at].manifest.kind!=RioMiniKind::Counter||value>9999)return false;
 auto next=std::unique_ptr<RioMiniRecord[]>(new(std::nothrow) RioMiniRecord[RIO_MINI_MAX]);if(!next)return false;
 for(unsigned i=0;i<count_;i++)next[i]=rows[i];next[at].state=value;return commit(next.get(),count_);
}
