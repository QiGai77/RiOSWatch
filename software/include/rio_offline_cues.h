#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define RIO_MAX_OFFLINE_CUES 4
#define RIO_OFFLINE_CUE_HORIZON 21600LL
typedef struct {char key[33];int64_t due_at;} RioOfflineCue;
typedef struct {bool available;uint8_t count;int64_t issued_at,valid_until;RioOfflineCue items[RIO_MAX_OFFLINE_CUES];} RioOfflinePlan;

static inline bool rio_offline_key_valid(const char* s){
    if(!s||!memchr(s,0,33)||strlen(s)!=32)return false;
    for(unsigned i=0;i<32;++i)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
    return true;
}
static inline bool rio_offline_notice_key(const char* id,char out[33]){
    static const char prefix[]="rio.personal.";
    if(!id||strncmp(id,prefix,sizeof(prefix)-1)||strlen(id)!=sizeof(prefix)-1+32)return false;
    const char* key=id+sizeof(prefix)-1;
    if(!rio_offline_key_valid(key))return false;
    memcpy(out,key,33);return true;
}
/* A bounded local wake-dedup hint, not an authorization ID. This keeps
 * a stable identity across a transient filter or visible-list rotation
 * without retaining the remote notification's text or raw identifier. */
static inline uint64_t rio_notice_wake_identity(const char* id){
    if(!id||!*id)return 0;
    uint64_t h=14695981039346656037ULL;
    for(const unsigned char* p=(const unsigned char*)id;*p;++p)h=(h^*p)*1099511628211ULL;
    return h?h:1;
}
static inline bool rio_offline_plan_valid(const RioOfflinePlan* p){
    if(!p||!p->available||p->count>RIO_MAX_OFFLINE_CUES||p->issued_at<1577836800LL
        ||p->valid_until>4102444799LL||p->valid_until<=p->issued_at||p->valid_until-p->issued_at>RIO_OFFLINE_CUE_HORIZON)return false;
    for(unsigned i=0;i<p->count;++i){
        const RioOfflineCue* c=&p->items[i];
        if(!rio_offline_key_valid(c->key)||c->due_at<=p->issued_at||c->due_at>=p->valid_until||(i&&c->due_at<p->items[i-1].due_at))return false;
        for(unsigned j=0;j<i;++j)if(!strcmp(c->key,p->items[j].key))return false;
    }
    return true;
}
#ifdef __cplusplus
namespace rio_offline {
class Cache {
    RioOfflinePlan plan_{};
    uint32_t remaining_ms_=0;
    struct Fired {char key[33];uint32_t remaining_ms;};
    Fired fired_[8]{};
    unsigned fired_next_=0;
    void discard_plan(){plan_={};remaining_ms_=0;}
    void remove(unsigned i){
        for(unsigned j=i+1;j<plan_.count;++j)plan_.items[j-1]=plan_.items[j];
        plan_.items[--plan_.count]={};
    }
    void mark(const char* key){
        for(auto& f:fired_)if(f.remaining_ms&&!strcmp(f.key,key))return;
        auto& f=fired_[fired_next_++%8];memcpy(f.key,key,33);f.remaining_ms=uint32_t(RIO_OFFLINE_CUE_HORIZON*1000);
    }
public:
    // Generic cues deliberately contain no title, account data, tool, or write authority.
    void clear(){discard_plan();memset(fired_,0,sizeof fired_);fired_next_=0;}
    uint8_t count()const{return plan_.count;}
    bool fired(const char* key)const{
        if(!rio_offline_key_valid(key))return false;
        for(const auto& f:fired_)if(f.remaining_ms&&!strcmp(f.key,key))return true;
        return false;
    }
    bool replace(const RioOfflinePlan& p,bool trusted,int64_t now){
        if(!trusted){clear();return false;}
        // Missing/invalid plans revoke pending local cues immediately. Keep
        // only short-lived fired-key tombstones in this authenticated scope:
        // they convey no authority, and prevent duplicate live notifications
        // after a temporary service snapshot failure. Sign-out/clock loss
        // still calls clear() and removes both the plan and its tombstones.
        if(!rio_offline_plan_valid(&p)||now<p.issued_at-10||now>p.issued_at+120||now>=p.valid_until){discard_plan();return false;}
        plan_=p;remaining_ms_=uint32_t((p.valid_until-now>RIO_OFFLINE_CUE_HORIZON?RIO_OFFLINE_CUE_HORIZON:p.valid_until-now)*1000);
        for(unsigned i=0;i<plan_.count;)if(plan_.items[i].due_at<=now||fired(plan_.items[i].key))remove(i);else ++i;
        return true;
    }
    bool tick(uint32_t elapsed,bool trusted,int64_t now,bool offline,bool quiet){
        // Monotonic expiry prevents a wall-clock rollback extending the local lease.
        for(auto& f:fired_)f.remaining_ms=elapsed>=f.remaining_ms?0:f.remaining_ms-elapsed;
        if(!trusted){clear();return false;}
        if(!plan_.available)return false;
        if(elapsed>=remaining_ms_||now>=plan_.valid_until||now<plan_.issued_at-10){discard_plan();return false;}
        remaining_ms_-=elapsed;
        bool ring=false;
        for(unsigned i=0;i<plan_.count;){
            const auto c=plan_.items[i];
            if(c.due_at>now){++i;continue;}
            // A missed or suppressed cue is not marked read or silenced on the gateway.
            if(offline&&!quiet&&now-c.due_at<=60&&!fired(c.key)){mark(c.key);ring=true;}
            remove(i);
        }
        return ring;
    }
};
}
#endif
