#pragma once
#include "Arduino.h"
#include "WiFiClientSecure.h"
#include <map>
constexpr int HTTPC_DISABLE_FOLLOW_REDIRECTS=0;
constexpr int HTTPC_ERROR_READ_TIMEOUT=-11;
struct FixtureReply {int status;std::string body;std::map<std::string,std::string> headers;int stream_error=0;};
FixtureReply fixture_request(const std::string& url,const std::string& method,const std::string& body,const std::map<std::string,std::string>& headers);
class HTTPClient {
 std::string url;std::map<std::string,std::string> headers;
 FixtureReply reply{};
public:
 void setConnectTimeout(uint32_t){}void setTimeout(uint32_t){}void setFollowRedirects(int){}void setReuse(bool){}
 bool begin(WiFiClientSecure&,const String& u){url=u.c_str();return true;}
 void collectHeaders(const char**,unsigned){}
 void addHeader(const String& n,const String& v){headers[n.c_str()]=v.c_str();}
 int POST(uint8_t* body,size_t n){reply=fixture_request(url,"POST",std::string((const char*)body,n),headers);return reply.status;}
 int GET(){reply=fixture_request(url,"GET","",headers);return reply.status;}
 String header(const char* key){auto i=reply.headers.find(key);return i==reply.headers.end()?String():String(i->second);}
 int getSize(){return int(reply.body.size());}
 int writeToStream(Stream* s){int written=int(s->write((const uint8_t*)reply.body.data(),reply.body.size()));return reply.stream_error?reply.stream_error:written;}
 void end(){}
};
