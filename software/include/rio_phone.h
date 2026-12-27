#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
typedef enum {RIO_CALL_UNAVAILABLE=0,RIO_CALL_IDLE,RIO_CALL_RINGING,RIO_CALL_ACTIVE,RIO_CALL_HELD,RIO_CALL_DIALING} RioCallState;
typedef enum {RIO_PHONE_LINK_UNKNOWN=0,RIO_PHONE_LINK_CONNECTED,RIO_PHONE_LINK_NOT_PAIRED,RIO_PHONE_LINK_REVOKED,RIO_PHONE_LINK_LEASE_EXPIRED,RIO_PHONE_LINK_HEARTBEAT_LOST} RioPhoneLinkState;
typedef struct {bool connected,control,pending;RioCallState state;char target_id[65];RioPhoneLinkState link_state;uint16_t lease_seconds;} RioPhoneStatus;
static inline bool rio_phone_target_valid(const char* id){
    if(!id||!*id)return false;
    for(unsigned i=0;i<65;++i){unsigned char c=(unsigned char)id[i];if(!c)return i>0;
        if(!(c>='A'&&c<='Z')&&!(c>='a'&&c<='z')&&!(c>='0'&&c<='9')&&c!='_'&&c!='-'&&c!='.')return false;}
    return false;
}
static inline bool rio_phone_state_parse(const char* s,RioCallState* out){
    if(!s||!out)return false;
    const char* values[]={"unavailable","idle","ringing","active","held","dialing"};
    for(unsigned i=0;i<6;++i)if(!strcmp(s,values[i])){*out=(RioCallState)i;return true;}return false;
}
static inline bool rio_phone_link_parse(const char* s,RioPhoneLinkState* out){
    if(!s||!out)return false;
    const char* values[]={"unknown","connected","not_paired","revoked","lease_expired","heartbeat_lost"};
    for(unsigned i=1;i<6;++i)if(!strcmp(s,values[i])){*out=(RioPhoneLinkState)i;return true;}return false;
}
static inline bool rio_phone_status_valid(const RioPhoneStatus* p){
    if(!p||p->state<RIO_CALL_UNAVAILABLE||p->state>RIO_CALL_DIALING)return false;
    if(p->link_state<RIO_PHONE_LINK_UNKNOWN||p->link_state>RIO_PHONE_LINK_HEARTBEAT_LOST||p->lease_seconds>900)return false;
    if(p->link_state==RIO_PHONE_LINK_UNKNOWN){if(p->lease_seconds)return false;}
    else if((p->link_state==RIO_PHONE_LINK_CONNECTED)!=p->connected||(!p->connected&&p->lease_seconds))return false;
    if(!p->connected)return !p->control&&!p->pending&&p->state==RIO_CALL_UNAVAILABLE&&!p->target_id[0];
    if(p->state==RIO_CALL_UNAVAILABLE||p->state==RIO_CALL_IDLE)return !p->control&&!p->pending&&!p->target_id[0];
    return rio_phone_target_valid(p->target_id)&&(!p->pending||p->control);
}
static inline bool rio_phone_can_answer(const RioPhoneStatus* p){return rio_phone_status_valid(p)&&p->connected&&p->control&&!p->pending&&p->state==RIO_CALL_RINGING;}
static inline bool rio_phone_can_hangup(const RioPhoneStatus* p){return rio_phone_status_valid(p)&&p->connected&&p->control&&!p->pending&&(p->state==RIO_CALL_ACTIVE||p->state==RIO_CALL_HELD||p->state==RIO_CALL_DIALING);}
