#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define RIO_MAX_SKILLS 8
typedef enum {RIO_SKILLS_UNKNOWN=0,RIO_SKILLS_UNAVAILABLE,RIO_SKILLS_NOT_CONFIGURED,RIO_SKILLS_CONFIGURED} RioSkillsState;
typedef struct {RioSkillsState state;uint8_t count;bool truncated;char aliases[RIO_MAX_SKILLS][25];} RioSkillsSummary;
static inline bool rio_skills_state_parse(const char* s,RioSkillsState* out){
    if(!s||!out)return false;
    const char* names[]={"unknown","unavailable","not_configured","configured"};
    for(unsigned i=1;i<4;++i)if(!strcmp(s,names[i])){*out=(RioSkillsState)i;return true;}
    return false;
}
static inline bool rio_skill_alias_valid(const char* value){
    if(!value||!*value)return false;
    for(unsigned i=0;i<25;++i){unsigned char c=(unsigned char)value[i];if(!c)return i>0;
        bool alnum=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
        if(!alnum&&(!i||(c!='_'&&c!='-')))return false;}
    return false;
}
static inline bool rio_skills_valid(const RioSkillsSummary* s){
    if(!s||s->state<RIO_SKILLS_UNKNOWN||s->state>RIO_SKILLS_CONFIGURED||s->count>RIO_MAX_SKILLS)return false;
    if(s->state!=RIO_SKILLS_CONFIGURED)return !s->count&&!s->truncated;
    for(unsigned i=0;i<s->count;i++){if(!rio_skill_alias_valid(s->aliases[i]))return false;
        for(unsigned j=0;j<i;j++)if(!strcmp(s->aliases[i],s->aliases[j]))return false;}
    return true;
}
