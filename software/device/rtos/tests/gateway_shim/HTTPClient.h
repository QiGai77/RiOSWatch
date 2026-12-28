#pragma once
#include "Arduino.h"
#include "WiFiClientSecure.h"
#include <atomic>
#include <map>
constexpr int HTTPC_DISABLE_FOLLOW_REDIRECTS=0;
struct FixtureReply {int status;std::string body;std::map<std::string,std::string> headers;};
FixtureReply fixture_request(const std::string& url,const std::string& method,const std::string& body,const std::map<std::string,std::string>& headers);
inline std::atomic<unsigned> g_http_reuse_enabled_calls{0};
inline std::atomic<unsigned> g_http_reuse_disabled_calls{0};
class HTTPClient {
 std::string url;std::map<std::string,std::string> headers;
 FixtureReply reply{};
 bool reuse_flag=false;
public:
 void setConnectTimeout(uint32_t){}void setTimeout(uint32_t){}void setFollowRedirects(int){}
 void setReuse(bool v){reuse_flag=v;}
 bool begin(WiFiClientSecure& c,const String& u){
  url=u.c_str();
  headers.clear();
  if(reuse_flag)++g_http_reuse_enabled_calls;else ++g_http_reuse_disabled_calls;
  c.set_connected(true);
  return true;
 }
 void collectHeaders(const char**,unsigned){}
 void addHeader(const String& n,const String& v){headers[n.c_str()]=v.c_str();}
 int POST(uint8_t* body,size_t n){reply=fixture_request(url,"POST",std::string((const char*)body,n),headers);return reply.status;}
 int GET(){reply=fixture_request(url,"GET","",headers);return reply.status;}
 String header(const char* key){auto i=reply.headers.find(key);return i==reply.headers.end()?String():String(i->second);}
 int getSize(){return int(reply.body.size());}
 int writeToStream(Stream* s){return int(s->write((const uint8_t*)reply.body.data(),reply.body.size()));}
 void end(){headers.clear();}
};
