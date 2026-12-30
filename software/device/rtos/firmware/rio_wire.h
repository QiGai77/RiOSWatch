#pragma once
// Independent, allocation-free, bounded snapshot/ack decoder. No Arduino dependency.
#include "rio_app.h"
#include "rio_model_label.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
namespace rio_wire {
constexpr size_t MAX_BODY=49152;
constexpr size_t TASK_BODY=16384;
constexpr size_t MAX_TOKENS=2048;
constexpr size_t MAX_ATTACHMENTS=20;
struct Snap {uint32_t epoch=0,seq=0;uint8_t count=0; RioTask tasks[RIO_MAX_TASKS]{};uint8_t attachment_count=0;RioAttachment attachments[MAX_ATTACHMENTS]{};bool has_proposal=false;RioApproval proposal{};char digest[65]{};};
inline bool preview_meta(const char* width,const char* height,const char* sha,size_t len){
 if(!width||!height||!sha||strcmp(width,"160")||strcmp(height,"160")||strlen(sha)!=64||len!=51200)return false;
 for(unsigned i=0;i<64;i++)if(!((sha[i]>='0'&&sha[i]<='9')||(sha[i]>='a'&&sha[i]<='f')))return false;return true;
}
struct RemoteID {uint32_t id=0;char key[65]{};bool track=false;};
// Bounded LRU. Numeric IDs are monotonically allocated and never reused
// within a link generation, including when a remote key was evicted.
struct IdMap {
 RemoteID entries[128]{};uint16_t count=0;uint32_t next_id=0;
 uint32_t lookup(const char* key,bool track){
   if(!key||!*key||strnlen(key,65)>64)return 0;
   for(const char* c=key;*c;c++)if(!((*c>='A'&&*c<='Z')||(*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c=='_'||*c=='-'||*c=='.'||*c==':'))return 0;
   for(unsigned i=0;i<count;i++)if(entries[i].track==track&&!strcmp(entries[i].key,key)){
      RemoteID entry=entries[i];
      memmove(entries+i,entries+i+1,(count-i-1)*sizeof(RemoteID));entries[count-1]=entry;return entry.id;
   }
   if(next_id==UINT32_MAX)return 0;
   if(count==128){memmove(entries,entries+1,127*sizeof(RemoteID));--count;}
   auto& x=entries[count++];x.id=++next_id;x.track=track;strcpy(x.key,key);return x.id;
 }
 const RemoteID* get(uint32_t id)const{if(id)for(unsigned i=0;i<count;i++)if(entries[i].id==id)return &entries[i];return nullptr;}
};
struct Watch {
 RioWatchServices model{};RemoteID visible[RIO_MAX_NOTIFICATIONS+RIO_MAX_TRACKS+1]{};uint8_t count=0;bool paused=false;
 void add(const RemoteID* entry){if(!entry)return;for(unsigned i=0;i<count;i++)if(visible[i].id==entry->id)return;
   if(count<sizeof(visible)/sizeof(*visible))visible[count++]=*entry;}
};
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
 bool string(int i,char* out,size_t cap,bool sanitize=false,bool truncate=false)const{
   if(i<0||i>=used||t[i].type!='"'||!cap)return false;
   size_t a=t[i].begin+1,b=t[i].end-1,k=0;bool clipped=false;
   while(a<b){
      uint32_t code=(unsigned char)p[a++];
      if(code=='\\'){
         unsigned char c=p[a++];
         if(c=='u'){
            code=0;for(int j=0;j<4;j++)code=code*16+hex(p[a++]);
            if(code>=0xd800&&code<=0xdbff){
               if(a+6>b||p[a++]!='\\'||p[a++]!='u')return false;
               uint32_t low=0;for(int j=0;j<4;j++)low=low*16+hex(p[a++]);
               if(low<0xdc00||low>0xdfff)return false;code=0x10000+((code-0xd800)<<10)+(low-0xdc00);
            }else if(code>=0xdc00&&code<=0xdfff)return false;
         }else if(sanitize&&(c=='n'||c=='t'||c=='r'))code=' ';
         else if(c=='"'||c=='\\'||c=='/')code=c;
         else return false;
      }else if(code>=0x80){
         unsigned more;uint32_t min;
         if((code&0xe0)==0xc0){code&=31;more=1;min=0x80;}
         else if((code&0xf0)==0xe0){code&=15;more=2;min=0x800;}
         else if((code&0xf8)==0xf0){code&=7;more=3;min=0x10000;}
         else return false;
         if(a+more>b)return false;
         while(more--){unsigned char c=p[a++];if((c&0xc0)!=0x80)return false;code=(code<<6)|(c&63);}
         if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff))return false;
      }
      if(sanitize&&(code==9||code==10||code==13))code=' ';
      if(code<32||code==127)return false;
      if(sanitize&&((code>=0x80&&code<=0x9f)||(code>=0x200b&&code<=0x200f)||(code>=0x2028&&code<=0x202e)||(code>=0x2060&&code<=0x206f)||code==0xfeff))continue;
      unsigned char bytes[4];size_t len=0;
      if(code<128)bytes[len++]=code;
      else if(code<2048){bytes[len++]=0xc0|(code>>6);bytes[len++]=0x80|(code&63);}
      else if(code<65536){bytes[len++]=0xe0|(code>>12);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}
      else {bytes[len++]=0xf0|(code>>18);bytes[len++]=0x80|((code>>12)&63);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}
      // Validate the entire source even after the output buffer fills.
      if(clipped||k+len>=cap){if(!truncate)return false;clipped=true;continue;}
      for(size_t j=0;j<len;j++)out[k++]=bytes[j];
   }
   if(clipped&&cap>=4){
      const size_t limit=cap-4;
      // Remove complete final codepoints to make room for a visible ellipsis.
      if(k>limit){k=limit;while(k&&((unsigned char)out[k]&0xc0)==0x80)--k;}
      memcpy(out+k,"...",3);k+=3;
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
      int unknown=field(i,"outcome_unconfirmed");
      if(unknown==-2||(unknown>=0&&!boolean(unknown,k.outcome_unconfirmed)))return false;
      if(k.outcome_unconfirmed&&(k.state!=RIO_TASK_FAILED||k.can_resume||k.can_stop))return false;
      s.count++;
   }
   int attachments=field(0,"attachments");
   if(attachments<0||t[attachments].type!='[')return false;
   for(int i=attachments+1;i<t[attachments].next;i=t[i].next){
      if(s.attachment_count>=MAX_ATTACHMENTS||t[i].type!='{')return false;
      RioAttachment& f=s.attachments[s.attachment_count];
      if(!u32(i,"id",f.id)||!f.id||!u32(i,"task_id",f.task_id)||!f.task_id||
        !boolean(field(i,"is_image"),f.is_image)||!string(field(i,"name"),f.name,sizeof(f.name))||!*f.name)return false;
      bool known=false;for(unsigned j=0;j<s.count;j++)known|=s.tasks[j].id==f.task_id;if(!known)return false;
      for(unsigned j=0;j<s.attachment_count;j++)if(s.attachments[j].id==f.id)return false;
      int z=field(i,"size");if(z==-2||(z>=0&&(!u32(i,"size",f.size_bytes)||f.size_bytes>8*1024*1024)))return false;
      int m=field(i,"mime");if(m==-2||(m>=0&&!string(m,f.mime,sizeof(f.mime))))return false;
      s.attachment_count++;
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
      int tid=field(p,"task_id");if(tid==-2||(tid>=0&&!u32(p,"task_id",s.proposal.task_id)))return false;
      if(s.proposal.task_id){bool found=false;for(unsigned i=0;i<s.count;i++)found|=s.tasks[i].id==s.proposal.task_id;if(!found)return false;}
      int step=field(p,"agent_step");
      if(step==-2)return false;
      if(step>=0){uint32_t n=0;if(!u32(p,"agent_step",n)||n<1||n>2)return false;s.proposal.agent_step=uint8_t(n);}
      s.has_proposal=s.proposal.expires_in_ms>0;
   }
   out=s;return true;
 }
 bool watch(Watch& out,IdMap& ids){
   if(!parse())return false;memset(&out,0,sizeof(out));auto& w=out.model;w.music_position_ms=-1;w.music_volume=255;
   auto status=[&](int i,RioDataStatus& dst)->bool{
     char x[20];if(!string(field(i,"status"),x,sizeof(x)))return false;
     if(!strcmp(x,"available"))dst=RIO_DATA_AVAILABLE;
     else if(!strcmp(x,"stale"))dst=RIO_DATA_STALE;
     else if(!strcmp(x,"unavailable"))dst=RIO_DATA_UNAVAILABLE;else return false;return true;};
   auto display=[&](int i,char* dest,size_t cap,bool required)->bool{
     if(i==-1&&!required){*dest=0;return true;}char tmp[2049];if(!string(i,tmp,sizeof(tmp),true))return false;
     size_t len=strlen(tmp);if(len>=cap){len=cap-1;while(len&&((unsigned char)tmp[len]&0xc0)==0x80)--len;}
     memcpy(dest,tmp,len);dest[len]=0;bool visible=false;for(size_t j=0;j<len;j++)if(dest[j]!=' ')visible=true;
     if(!visible&&!required){*dest=0;return true;}return visible;
   };
   auto real=[&](int i,float& dst,float lo,float hi)->bool{
      if(i<0||i>=used||t[i].type!='0')return false;
      size_t len=t[i].end-t[i].begin;if(!len||len>=48)return false;
      char b[48];memcpy(b,p+t[i].begin,len);b[len]=0;char* e=nullptr;float f=strtof(b,&e);if(!e||*e||!isfinite(f)||f<lo||f>hi)return false;dst=f;return true;
   };
   int overview=field(0,"agent_ui");if(overview>=0){RioAgentOverview a{};bool ok=boolean(field(overview,"available"),a.available)&&boolean(field(overview,"provider_ready"),a.provider_ready)&&u32(overview,"provider_calls",a.provider_calls)&&u32(overview,"local_calls",a.local_calls)&&u32(overview,"token_reports",a.token_reports)&&u32(overview,"reported_tokens",a.reported_tokens)&&u32(overview,"last_provider_ms",a.last_provider_ms)&&u32(overview,"readonly_auto_count",a.readonly_auto_count)&&display(field(overview,"model"),a.model,sizeof a.model,false)&&display(field(overview,"voice"),a.voice,sizeof a.voice,false);
    int m=field(overview,"memory");if(ok&&boolean(field(m,"available"),a.memory_available)&&a.memory_available){ok=u32(m,"count",a.memory_count);int xs=field(m,"items");if(xs>=0&&t[xs].type=='[')for(int i=xs+1;ok&&i<t[xs].next&&a.memory_rows<RIO_AGENT_MEMORY_ROWS;i=t[i].next){auto&r=a.memory[a.memory_rows];ok=display(field(i,"key"),r.key,sizeof r.key,true)&&display(field(i,"kind"),r.kind,sizeof r.kind,false);if(ok)++a.memory_rows;}}
    int xs=field(overview,"schedules");if(xs>=0&&t[xs].type=='[')for(int i=xs+1;ok&&i<t[xs].next&&a.schedule_rows<RIO_AGENT_SCHEDULE_ROWS;i=t[i].next){auto&r=a.schedules[a.schedule_rows];ok=display(field(i,"title"),r.title,sizeof r.title,true)&&display(field(i,"kind"),r.kind,sizeof r.kind,false)&&boolean(field(i,"enabled"),r.enabled)&&num(field(i,"due"),r.due);if(ok)++a.schedule_rows;}int q=field(overview,"quiet");int64_t st,en,tz;bool enabled;if(q>=0&&boolean(field(q,"enabled"),enabled)&&num(field(q,"start_min"),st)&&num(field(q,"end_min"),en)&&num(field(q,"utc_offset_min"),tz)&&st>=0&&st<1440&&en>=0&&en<1440&&tz>=-840&&tz<=840){a.quiet_available=true;a.quiet_enabled=enabled;a.quiet_start=st;a.quiet_end=en;a.quiet_offset=tz;}if(ok)w.agent=a;
   }
   int weather=field(0,"weather"),notice=field(0,"notifications"),music=field(0,"music"),dev=field(0,"device");
   if(!status(weather,w.weather.status)||!status(notice,w.notifications_status)||!status(music,w.music_status))return false;
   if(w.weather.status==RIO_DATA_AVAILABLE){
     int current=field(weather,"current");int64_t code;
     if(!display(field(weather,"location"),w.weather.location,sizeof(w.weather.location),true)||
       !real(field(current,"temperature_c"),w.weather.temperature_c,-100,100)||!num(field(current,"weather_code"),code)||code< -32768||code>32767||
       !display(field(current,"description"),w.weather.description,sizeof(w.weather.description),false))return false;
     w.weather.weather_code=int16_t(code);
     int64_t tz;if(num(field(weather,"utc_offset_minutes"),tz)&&tz>=-840&&tz<=840){w.weather.offset_valid=true;w.weather.local_offset_minutes=int16_t(tz);}
     const int hourly=field(weather,"hourly");if(hourly>=0&&t[hourly].type=='[')for(int i=hourly+1;i<t[hourly].next&&w.weather.hourly_count<RIO_WEATHER_HOURS;i=t[i].next){RioWeatherHour h{};int64_t c;if(!num(field(i,"time"),h.utc_seconds)||h.utc_seconds<1577836800LL||h.utc_seconds>4102444800LL||!real(field(i,"temperature_c"),h.temperature_c,-100,100)||!num(field(i,"weather_code"),c)||c<0||c>99||(w.weather.hourly_count&&h.utc_seconds<=w.weather.hourly[w.weather.hourly_count-1].utc_seconds))continue;h.weather_code=int16_t(c);w.weather.hourly[w.weather.hourly_count++]=h;}
     int64_t rise,set;if(num(field(weather,"sunrise_at"),rise)&&num(field(weather,"sunset_at"),set)&&rise>=1577836800LL&&set>rise&&set<=4102444800LL){w.weather.sunrise_at=rise;w.weather.sunset_at=set;}

   }
   uint32_t unread;if(!u32(notice,"unread",unread)||unread>65535)return false;w.unread=unread;
   int items=field(notice,"items");if(items<0||t[items].type!='[')return false;
   for(int i=items+1;i<t[items].next&&w.notification_count<RIO_MAX_NOTIFICATIONS;i=t[i].next){
     auto& row=w.notifications[w.notification_count];char key[65];int64_t timestamp;
     if(!string(field(i,"id"),key,sizeof(key)))return false;
     char source[32];if(string(field(i,"source"),source,sizeof source)&&!strcmp(source,"personal_reminder"))(void)rio_offline_notice_key(key,row.offline_key);
     if(!(row.id=ids.lookup(key,false)))continue; // invalid/exhausted ID cannot disable unrelated services
     row.wake_identity=rio_notice_wake_identity(key);
     if(!boolean(field(i,"read"),row.read)||
       !display(field(i,"app"),row.app,sizeof(row.app),false)||!display(field(i,"title"),row.title,sizeof(row.title),true)||
       !display(field(i,"body"),row.body,sizeof(row.body),false))return false;
     int stamp=field(i,"received_at");if(num(stamp,timestamp)&&timestamp>=0)snprintf(row.received_at,sizeof(row.received_at),"%lld",(long long)timestamp);
     else if(!display(stamp,row.received_at,sizeof(row.received_at),false))return false;
     for(unsigned j=0;j<w.notification_count;j++)if(w.notifications[j].id==row.id)return false;out.add(ids.get(row.id));w.notification_count++;
   }
   int calendar=field(0,"calendar");
   if(calendar>=0){
     if(!status(calendar,w.calendar_status))return false;
     if(w.calendar_status==RIO_DATA_AVAILABLE){
       int events=field(calendar,"events");if(events<0||t[events].type!='[')return false;
       for(int i=events+1;i<t[events].next&&w.calendar_count<RIO_MAX_EVENTS;i=t[i].next){
         auto& e=w.calendar[w.calendar_count];if(!display(field(i,"title"),e.title,sizeof(e.title),true)||!num(field(i,"starts_at"),e.starts_at)||!num(field(i,"ends_at"),e.ends_at)||e.starts_at<1577836800LL||e.ends_at<=e.starts_at||e.ends_at>4102444799LL)return false;
         ++w.calendar_count;
       }
     }
   }
   int phone=field(0,"phone");
   if(phone>=0){
     RioPhoneStatus p{};int c=field(phone,"call");char state[20];int target=field(c,"id");
     bool ok=boolean(field(phone,"connected"),p.connected)&&boolean(field(phone,"pending"),p.pending)&&boolean(field(c,"control"),p.control)
       &&string(field(c,"state"),state,sizeof(state))&&rio_phone_state_parse(state,&p.state)&&target>=0;
     if(ok&&t[target].type!='n')ok=string(target,p.target_id,sizeof(p.target_id));
     int link=field(phone,"link_state"),lease=field(phone,"lease_seconds");
     if(ok&&(link>=0||lease>=0)){char reason[24];int64_t secs=0;
       ok=string(link,reason,sizeof reason)&&rio_phone_link_parse(reason,&p.link_state)&&num(lease,secs)&&secs>=0&&secs<=900;
       if(ok)p.lease_seconds=uint16_t(secs);
     }
     if(ok&&rio_phone_status_valid(&p))w.phone=p;
   }
   int connectors=field(0,"connectors");
   if(connectors>=0){for(unsigned i=0;i<RIO_CONNECTOR_COUNT;++i){char state[32];
     if(string(field(connectors,rio_connector_key(i)),state,sizeof state))rio_connector_parse(state,&w.connectors[i]);
   }}
   int skill_status=field(0,"skills");
   if(skill_status>=0){
     RioSkillsSummary skills{};char state[24];int names=field(skill_status,"aliases");
     bool ok=string(field(skill_status,"state"),state,sizeof state)&&rio_skills_state_parse(state,&skills.state)&&boolean(field(skill_status,"truncated"),skills.truncated)&&names>=0&&t[names].type=='[';
     if(ok){for(int i=names+1;i<t[names].next;i=t[i].next){
       if(skills.count>=RIO_MAX_SKILLS||!string(i,skills.aliases[skills.count],sizeof skills.aliases[0])||!rio_skill_alias_valid(skills.aliases[skills.count])){ok=false;break;}
       ++skills.count;
     }}
     if(ok&&rio_skills_valid(&skills))w.skills=skills;
   }
   int automations=field(0,"automations");
   if(automations>=0){
     RioAutomationSummary summary{};char state[20];int64_t schedules=0,hooks=0,pending=0,next=-1;int due=field(automations,"next_in_s");
     bool ok=string(field(automations,"status"),state,sizeof state)&&!strcmp(state,"available")
       &&num(field(automations,"schedules"),schedules)&&schedules>=0&&schedules<=16
       &&num(field(automations,"hooks"),hooks)&&hooks>=0&&hooks<=16
       &&num(field(automations,"pending"),pending)&&pending>=0&&pending<=128&&due>=0;
     if(ok&&t[due].type!='n')ok=num(due,next)&&next>=0&&next<=INT32_MAX;
     if(ok){summary.available=true;summary.schedules=uint8_t(schedules);summary.hooks=uint8_t(hooks);summary.pending=uint8_t(pending);summary.next_in_s=int32_t(next);
       if(rio_automation_valid(&summary))w.automations=summary;}
   }
   int offline=field(0,"offline_cues");
   if(offline>=0){
     RioOfflinePlan plan{};char status[20];int rows=field(offline,"items");
     bool ok=string(field(offline,"status"),status,sizeof status)&&!strcmp(status,"available")&&num(field(offline,"issued_at"),plan.issued_at)&&num(field(offline,"valid_until"),plan.valid_until)&&rows>=0&&t[rows].type=='[';
     if(ok){for(int i=rows+1;i<t[rows].next;i=t[i].next){
       if(plan.count>=RIO_MAX_OFFLINE_CUES){ok=false;break;}
       auto& cue=plan.items[plan.count];
       if(!string(field(i,"key"),cue.key,sizeof cue.key)||!num(field(i,"due_at"),cue.due_at)){ok=false;break;}
       ++plan.count;
     }}
     plan.available=ok;if(rio_offline_plan_valid(&plan))w.offline_cues=plan;
   }
   int fields=field(dev,"fields");
   auto measure=[&](const char* key,RioServiceNumber& dst,float lo,float hi,bool flag=false)->bool{
     int i=field(fields,key);if(i==-1)return true;if(!status(i,dst.status))return false;
     if(dst.status!=RIO_DATA_AVAILABLE){dst.value=0;return true;}
     bool b;int value=field(i,"value");if(flag){if(!boolean(value,b))return false;dst.value=b?1:0;return true;}
     if(!real(value,dst.value,lo,hi)){dst.status=RIO_DATA_UNAVAILABLE;dst.value=0;}return true;
   };
   if(!measure("battery_pct",w.battery_pct,0,100)||!measure("charging",w.charging,0,1,true)
    ||!measure("accel_x_g",w.accel_x_g,-16,16)||!measure("accel_y_g",w.accel_y_g,-16,16)
    ||!measure("accel_z_g",w.accel_z_g,-16,16)||!measure("noise_dbfs",w.noise_dbfs,-160,0))return false;
   char state[20];uint32_t vol;
   if(!boolean(field(music,"playing"),w.music_playing)||!string(field(music,"state"),state,sizeof(state))||!u32(music,"volume",vol)||vol>100)return false;
   if(strcmp(state,"playing")&&strcmp(state,"paused")&&strcmp(state,"stopped")&&strcmp(state,"unavailable")&&strcmp(state,"completed"))return false;
   if(w.music_playing!=(!strcmp(state,"playing")))return false;w.music_volume=vol;out.paused=!strcmp(state,"paused");
   auto track=[&](int i,RioTrack& row)->bool{
     char key[65];if(!string(field(i,"id"),key,sizeof(key)))return false;
     row.id=ids.lookup(key,true);
     if(!row.id)return true; // skip an unmappable track, preserve other watch fields
     if(!u32(i,"duration_ms",row.duration_ms)||
     !display(field(i,"title"),row.title,sizeof(row.title),true)||!display(field(i,"artist"),row.artist,sizeof(row.artist),false))return false;
     out.add(ids.get(row.id));return true;};
   int selected=field(music,"selected");if(selected<0)return false;
   if(t[selected].type!='n'){if(!track(selected,w.music_selected))return false;w.music_selected_valid=w.music_selected.id!=0;if(!w.music_selected_valid)w.music_playing=false;}
   int playlist=field(music,"playlist");if(playlist<0||t[playlist].type!='[')return false;
   for(int i=playlist+1;i<t[playlist].next&&w.playlist_count<RIO_MAX_TRACKS;i=t[i].next){
     if(!track(i,w.playlist[w.playlist_count]))return false;
     if(!w.playlist[w.playlist_count].id)continue;
     for(unsigned j=0;j<w.playlist_count;j++)if(w.playlist[j].id==w.playlist[w.playlist_count].id)return false;w.playlist_count++;
   }
   int pos=field(music,"position_ms");if(pos<0)return false;
   if(t[pos].type!='n'){int64_t ms;if(!num(pos,ms)||ms<0)return false;if(w.music_selected_valid){if(ms>w.music_selected.duration_ms)return false;w.music_position_ms=ms;}else if(t[selected].type=='n')return false;}
   return true;
 }
 bool task_rejected(){bool ok=true;char error[80]{};return parse()&&boolean(field(0,"ok"),ok)&&!ok&&string(field(0,"error"),error,sizeof error)&&error[0];}
 bool ack(uint32_t expected){bool ok;uint32_t id;return parse()&&boolean(field(0,"ok"),ok)&&ok&&u32(0,"task_id",id)&&id==expected;}
 bool approval_ack(uint32_t id,uint32_t epoch,const char* digest,bool approve){
   bool ok;uint32_t actual,e;char d[65],state[32];
   if(!parse()||!boolean(field(0,"ok"),ok)||!ok)return false;
   int p=field(0,"proposal");
   if(!u32(p,"id",actual)||actual!=id||!u32(p,"session_epoch",e)||e!=epoch||
     !string(field(p,"digest"),d,sizeof(d))||strcmp(d,digest)||!string(field(p,"state"),state,sizeof(state)))return false;
   return approve?(!strcmp(state,"submitted")||!strcmp(state,"awaiting_operator")):!strcmp(state,"rejected");
 }
 bool chat_reply(bool& ok,char* text,size_t cap,char* error,size_t error_cap,char* label=nullptr,size_t label_cap=0){
   if(!text||!error||!cap||!error_cap)return false;text[0]=0;error[0]=0;
   if(!parse()||!boolean(field(0,"ok"),ok))return false;
   if(ok){
     if(label&&label_cap){char engine[16]{},provider[32]{};const int ei=field(0,"engine"),pi=field(0,"model_provider");
       if(ei>=0&&!string(ei,engine,sizeof engine))strcpy(engine,"unknown");
       if(pi>=0&&!string(pi,provider,sizeof provider))strcpy(provider,"unknown");
       snprintf(label,label_cap,"%s",rio_model_label(engine,provider));
     }
     return string(field(0,"text"),text,cap,true,true)&&text[0];
   }
   int e=field(0,"error");if(e>=0)string(e,error,error_cap,true,true);
   return true;
 }
};
} // namespace rio_wire
