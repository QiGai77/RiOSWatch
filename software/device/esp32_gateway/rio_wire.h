#pragma once
// Independent, allocation-free, bounded snapshot/ack decoder. No Arduino dependency.
#include "rio_app.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace rio_wire {
constexpr size_t MAX_BODY=16384;
constexpr size_t MAX_TOKENS=1024;
struct Snap {uint32_t epoch=0,seq=0;uint8_t count=0; RioTask tasks[RIO_MAX_TASKS]{};bool has_proposal=false;RioApproval proposal{};char digest[65]{};};
struct Token {uint16_t begin,end,next;char type;};
class Parser {
 const char* p;size_t n,pos=0;uint16_t used=0;Token t[MAX_TOKENS]{};
 static bool digit(char x){return x>='0'&&x<='9';}
 static int hex(char x){return digit(x)?x-'0':x>='a'&&x<='f'?x-'a'+10:x>='A'&&x<='F'?x-'A'+10:-1;}
 void ws(){while(pos<n&&(p[pos]==' '||p[pos]=='\n'||p[pos]=='\r'||p[pos]=='\t'))++pos;}
 bool string_scan(){
   if(pos>=n||p[pos++]!='"')return false;
   while(pos<n){unsigned char c=p[pos++];if(c=='"')return true;if(c<32)return false;
      if(c=='\\'){if(pos>=n)return false;c=p[pos++];if(c=='u'){for(int i=0;i<4;i++)if(pos>=n||hex(p[pos++])<0)return false;}
      else if(!strchr("\\\"/bfnrt",c))return false;}}
   return false;
 }
 bool value(unsigned depth){
   ws();if(depth>12||pos>=n||used>=MAX_TOKENS)return false;
   auto id=used++; t[id].begin=pos; char c=p[pos];t[id].type=c;
   if(c=='{'||c=='['){
      ++pos;ws();char close=c=='{'?'}':']';
      if(pos<n&&p[pos]==close)++pos;
      else for(;;){
         if(c=='{'){ws();if(pos>=n||p[pos]!='"'||!value(depth+1))return false;ws();if(pos>=n||p[pos++]!=':')return false;}
         if(!value(depth+1))return false;ws();if(pos>=n)return false;
         if(p[pos]==close){++pos;break;}if(p[pos++]!=',')return false;
      }
   }else if(c=='"'){if(!string_scan())return false;}
   else if(c=='t'||c=='f'||c=='n'){const char* k=c=='t'?"true":c=='f'?"false":"null";size_t len=strlen(k);if(n-pos<len||memcmp(p+pos,k,len))return false;pos+=len;}
   else {
      t[id].type='0';if(c=='-')++pos;if(pos>=n||!digit(p[pos]))return false;
      if(p[pos]=='0')++pos;else while(pos<n&&digit(p[pos]))++pos;
      if(pos<n&&p[pos]=='.'){++pos;if(pos>=n||!digit(p[pos]))return false;while(pos<n&&digit(p[pos]))++pos;}
      if(pos<n&&(p[pos]=='e'||p[pos]=='E')){++pos;if(pos<n&&(p[pos]=='+'||p[pos]=='-'))++pos;if(pos>=n||!digit(p[pos]))return false;while(pos<n&&digit(p[pos]))++pos;}
   }
   t[id].end=pos;t[id].next=used;return true;
 }
 bool string(int i,char* out,size_t cap)const{
   if(i<0||i>=used||t[i].type!='"'||!cap)return false;
   size_t a=t[i].begin+1,b=t[i].end-1,k=0;
   while(a<b){unsigned char c=p[a++];uint32_t code=c;
      if(c=='\\'){c=p[a++];if(c=='u'){code=0;for(int j=0;j<4;j++)code=code*16+hex(p[a++]);
         if(code>=0xd800&&code<=0xdbff){if(a+6>b||p[a++]!='\\'||p[a++]!='u')return false;uint32_t low=0;for(int j=0;j<4;j++)low=low*16+hex(p[a++]);if(low<0xdc00||low>0xdfff)return false;code=0x10000+((code-0xd800)<<10)+(low-0xdc00);}
         if(code>=0xdc00&&code<=0xdfff)return false;
         unsigned char bytes[4];size_t len=0;if(code<128)bytes[len++]=code;else if(code<2048){bytes[len++]=0xc0|(code>>6);bytes[len++]=0x80|(code&63);}else if(code<65536){bytes[len++]=0xe0|(code>>12);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}else{bytes[len++]=0xf0|(code>>18);bytes[len++]=0x80|((code>>12)&63);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}
         if(code<32||code==127||k+len>=cap)return false;for(size_t j=0;j<len;j++)out[k++]=bytes[j];continue;
      }else if(c!='"'&&c!='\\'&&c!='/')return false;
      }
      if(c<32||c==127||k+1>=cap)return false;out[k++]=c;
   }
   out[k]=0;return true;
 }
 int field(int object,const char* key)const{
   if(object<0||object>=used||t[object].type!='{')return -1;
   int result=-1;char buf[64];
   for(int i=object+1;i<t[object].next;){int v=t[i].next;if(v>=t[object].next)return -1;
      if(string(i,buf,sizeof(buf))&&!strcmp(buf,key)){if(result>=0)return -2;result=v;}
      i=t[v].next;
   }return result;
 }
 bool num(int i,int64_t& out)const{
   if(i<0||i>=used||t[i].type!='0')return false;size_t a=t[i].begin,b=t[i].end;bool neg=p[a]=='-';if(neg)++a;uint64_t v=0;
   for(;a<b;a++){if(!digit(p[a])||v>4294967295ULL)return false;v=v*10+uint64_t(p[a]-'0');}if(v>4294967295ULL)return false;out=neg?-int64_t(v):int64_t(v);return true;
 }
 bool u32(int obj,const char* key,uint32_t& x)const{int64_t a;if(!num(field(obj,key),a)||a<0)return false;x=a;return true;}
 bool boolean(int i,bool& x)const{if(i<0||i>=used)return false;if(t[i].type=='t'){x=true;return true;}if(t[i].type=='f'){x=false;return true;}return false;}
 bool parse(){if(!p||!n||n>MAX_BODY||!value(0))return false;ws();return pos==n&&t[0].type=='{';}
public:
 Parser(const char* body,size_t size):p(body),n(size){}
 bool snapshot(Snap& out){
   if(!parse())return false;Snap s;char str[64];uint32_t v;
   if(!u32(0,"session_epoch",s.epoch)||!s.epoch||!u32(0,"seq",s.seq)||!s.seq||!string(field(0,"service"),str,sizeof(str))||strcmp(str,"online"))return false;
   int a=field(0,"tasks");if(a<0||t[a].type!='[')return false;
   for(int i=a+1;i<t[a].next;i=t[i].next){
      if(s.count>=RIO_MAX_TASKS||t[i].type!='{')return false;RioTask& k=s.tasks[s.count];
      if(!u32(i,"id",k.id)||!k.id)return false;for(unsigned j=0;j<s.count;j++)if(s.tasks[j].id==k.id)return false;
      if(!string(field(i,"state"),str,sizeof(str)))return false;
      if(!strcmp(str,"running"))k.state=RIO_TASK_RUNNING;else if(!strcmp(str,"paused"))k.state=RIO_TASK_PAUSED;
      else if(!strcmp(str,"queued")||!strcmp(str,"waiting"))k.state=RIO_TASK_WAITING;
      else if(!strcmp(str,"completed"))k.state=RIO_TASK_DONE;else if(!strcmp(str,"failed"))k.state=RIO_TASK_FAILED;
      else if(!strcmp(str,"cancelled"))k.state=RIO_TASK_CANCELLED;else return false;
      if(!string(field(i,"kind"),str,sizeof(str)))return false;
      if(!strcmp(str,"files")||!strcmp(str,"generate")||!strcmp(str,"hash"))k.kind=RIO_KIND_FILE;
      else if(!strcmp(str,"computer"))k.kind=RIO_KIND_COMPUTER;else if(!strcmp(str,"phone"))k.kind=RIO_KIND_PHONE;
      else if(!strcmp(str,"code"))k.kind=RIO_KIND_CODE;else if(!strcmp(str,"document"))k.kind=RIO_KIND_PDF;else k.kind=RIO_KIND_GENERAL;
      int64_t pr;if(!num(field(i,"progress"),pr)||pr< -1||pr>100)return false;k.progress=int(pr);
      if(!string(field(i,"title"),k.title,sizeof(k.title))||!*k.title||!string(field(i,"subtitle"),k.subtitle,sizeof(k.subtitle)))return false;
      if(!u32(i,"shots",v)||v>255)return false;k.shots=v;if(!u32(i,"files",v)||v>255)return false;k.files=v;
      if(!boolean(field(i,"can_resume"),k.can_resume)||!boolean(field(i,"can_stop"),k.can_stop))return false;
      s.count++;
   }
   int p=field(0,"proposal");if(p==-2)return false;
   if(p>=0&&t[p].type!='n'){
      if(t[p].type!='{'||!u32(p,"id",s.proposal.id)||!s.proposal.id||!u32(p,"expires_in_ms",s.proposal.expires_in_ms)
       ||s.proposal.expires_in_ms>300000||!string(field(p,"scope"),s.proposal.scope,sizeof(s.proposal.scope))||!*s.proposal.scope
       ||!string(field(p,"action"),s.proposal.action,sizeof(s.proposal.action))||!*s.proposal.action
       ||!string(field(p,"digest"),s.digest,sizeof(s.digest))||strlen(s.digest)!=64
       ||!string(field(p,"state"),str,sizeof(str))||strcmp(str,"pending"))return false;
      uint32_t epoch;if(!u32(p,"session_epoch",epoch)||epoch!=s.epoch)return false;
      for(unsigned i=0;i<64;i++)if(!(digit(s.digest[i])||(s.digest[i]>='a'&&s.digest[i]<='f')))return false;
      int tid=field(p,"task_id");if(tid>=0&&!u32(p,"task_id",s.proposal.task_id))return false;
      if(s.proposal.task_id){bool found=false;for(unsigned i=0;i<s.count;i++)found|=s.tasks[i].id==s.proposal.task_id;if(!found)return false;}
      int step=field(p,"agent_step");
      if(step==-2)return false;
      if(step>=0){uint32_t n=0;if(!u32(p,"agent_step",n)||n<1||n>2)return false;s.proposal.agent_step=uint8_t(n);}
      s.has_proposal=s.proposal.expires_in_ms>0;
   }
   out=s;return true;
 }
 bool ack(uint32_t expected){bool ok;uint32_t id;return parse()&&boolean(field(0,"ok"),ok)&&ok&&u32(0,"task_id",id)&&id==expected;}
 bool approval_ack(uint32_t id,uint32_t epoch,const char* digest,bool approve){
   bool ok;uint32_t actual,e;char d[65],state[32];
   if(!parse()||!boolean(field(0,"ok"),ok)||!ok)return false;
   int p=field(0,"proposal");
   if(!u32(p,"id",actual)||actual!=id||!u32(p,"session_epoch",e)||e!=epoch||
     !string(field(p,"digest"),d,sizeof(d))||strcmp(d,digest)||!string(field(p,"state"),state,sizeof(state)))return false;
   return approve?(!strcmp(state,"submitted")||!strcmp(state,"awaiting_operator")):!strcmp(state,"rejected");
 }
};
} // namespace rio_wire
