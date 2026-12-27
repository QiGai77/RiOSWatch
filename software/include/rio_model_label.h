#pragma once
#include <string.h>
// Only constant labels are displayed; an untrusted gateway never controls UI markup.
inline const char* rio_model_label(const char* engine,const char* provider){
 if(engine&&strcmp(engine,"local")==0)return "Local";
 const bool pi=engine&&strcmp(engine,"pi")==0;
 if(provider&&strcmp(provider,"openai-codex")==0)return pi?"Pi / ChatGPT":"ChatGPT";
 if(provider&&strcmp(provider,"fixture")==0)return pi?"Pi / Test":"Test";
 if(!provider||!*provider||strcmp(provider,"deepseek")==0)return pi?"Pi / DeepSeek":"DeepSeek";
 return pi?"Pi Agent":"RIO";
}
