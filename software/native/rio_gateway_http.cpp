// Cross-platform loopback HTTP framing. No worker, UI or protocol state.
#include "rio_gateway_http.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#else
#include <curl/curl.h>
#include <openssl/sha.h>
#endif
#include <cctype>
#include <cstring>
#include <stdexcept>
namespace rio_gateway_host_detail {
constexpr size_t MAX_RESPONSE=512*1024; // one 466×466 RGB565 document frame, bounded
bool media_is(const Reply& r,const char* type){
 const size_t n=std::strlen(type);if(r.content_type.size()<n)return false;
 for(size_t i=0;i<n;++i)if(std::tolower((unsigned char)r.content_type[i])!=std::tolower((unsigned char)type[i]))return false;
 size_t i=n;while(i<r.content_type.size()&&(r.content_type[i]==' '||r.content_type[i]=='\t'))++i;
 return i==r.content_type.size()||r.content_type[i]==';';
}
static bool complete_body(const Reply& r){return !r.declared_length||*r.declared_length==r.body.size();}
static size_t header_receive(char* p,size_t a,size_t b,void* ctx){
    auto n=a*b;auto& r=*static_cast<Reply*>(ctx);
    if(n>2048)return 0;
    std::string l(p,n);
    if(l.rfind("HTTP/",0)==0){r=Reply{};return n;} // interim HTTP headers never leak into the final response
    auto at=l.find(':');if(at==std::string::npos)return n;
    auto key=l.substr(0,at),v=l.substr(at+1);
    for(auto& c:key)c=char(std::tolower(static_cast<unsigned char>(c)));
    auto first=v.find_first_not_of(" \t\r\n"),last=v.find_last_not_of(" \t\r\n");
    v=first==std::string::npos?"":v.substr(first,last-first+1);
    std::string* dest=nullptr;
    if(key=="x-width")dest=&r.width;else if(key=="x-height")dest=&r.height;else if(key=="x-sha256")dest=&r.sha;else if(key=="content-type")dest=&r.content_type;else if(key=="x-rio-session")dest=&r.epoch;else if(key=="x-task-id")dest=&r.task;else if(key=="x-attachment-id")dest=&r.attachment;else if(key=="x-page")dest=&r.page;else if(key=="x-pages")dest=&r.pages;else if(key=="x-zoom")dest=&r.zoom;else if(key=="x-tile-x")dest=&r.x;else if(key=="x-tile-y")dest=&r.y;
    if(dest||key=="content-length"||key=="transfer-encoding"){
      // The local Gateway emits each protocol/framing field exactly once.
      // Reject ambiguous duplicate headers rather than silently picking one.
      if(v.empty()||!r.critical_headers.insert(key).second)return 0;
      if(dest)*dest=v;
      else if(key=="content-length"){
        if(r.chunked||v.find_first_not_of("0123456789")!=std::string::npos)return 0;
        size_t length=0;for(char c:v){if(length>(MAX_RESPONSE-size_t(c-'0'))/10)return 0;length=10*length+size_t(c-'0');}r.declared_length=length;
      }else{
        for(auto& c:v)c=char(std::tolower((unsigned char)c));if(r.declared_length||v!="chunked")return 0;r.chunked=true;
      }
    }
    return n;
}
std::string sha256_hex(const std::string& s){
    unsigned char hash[32]{};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return {};
    NTSTATUS rc=BCryptHash(alg,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())),ULONG(s.size()),hash,sizeof hash);
    BCryptCloseAlgorithmProvider(alg,0);if(rc<0)return {};
#else
    SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),hash);
#endif
    constexpr char h[]="0123456789abcdef";std::string out;out.reserve(64);
    for(auto c:hash){out+=h[c>>4];out+=h[c&15];}return out;
}
static size_t receive(char* p,size_t s,size_t n,void* ctx) {
    size_t bytes=s*n; auto& out=*static_cast<std::string*>(ctx);
    if(bytes>MAX_RESPONSE-out.size())return 0;
    out.append(p,bytes);return bytes;
}
bool trusted_loopback(const std::string& s) {
    const std::string prefix="http://127.0.0.1:";
    if(s.rfind(prefix,0)!=0 || s.size()<=prefix.size()) return false;
    auto port=s.substr(prefix.size());
    if(port.size()>5||port.find_first_not_of("0123456789")!=std::string::npos)return false;
    return std::stoul(port)>0&&std::stoul(port)<=65535;
}
void http_initialize() {
#ifndef _WIN32
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("HTTP init failed");
#endif
}
void http_cleanup() {
#ifndef _WIN32
    curl_global_cleanup();
#endif
}
Reply http_request(const std::string& base, const std::string& token, const std::string& path,
                   const json* data, uint32_t epoch, long timeout, std::atomic<bool>* cancelled) {
#ifdef _WIN32
        // Only the same authenticated local endpoint is accepted. WinHTTP
        // never uses system proxies or follows redirects in this adapter.
        Reply r; auto widen=[](const std::string& v){return std::wstring(v.begin(),v.end());};
        struct Handle{HINTERNET h;~Handle(){if(h)WinHttpCloseHandle(h);}};
        Handle session{WinHttpOpen(L"RiOS Desktop/1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
        if(!session.h){r.transport_unavailable=true;return r;}
        WinHttpSetTimeouts(session.h,500,500,int(timeout),int(timeout));
        auto port=INTERNET_PORT(std::stoi(base.substr(std::string("http://127.0.0.1:").size())));
        Handle connection{WinHttpConnect(session.h,L"127.0.0.1",port,0)};
        auto widepath=widen(path);
        Handle request{connection.h?WinHttpOpenRequest(connection.h,data?L"POST":L"GET",widepath.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0):nullptr};
        if(!request.h){r.transport_unavailable=true;return r;}
        DWORD redirect=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&redirect,sizeof redirect))return r;
        std::string head="Authorization: Bearer "+token+"\r\nContent-Type: application/json\r\n";
        if(epoch)head+="X-RIO-Session: "+std::to_string(epoch)+"\r\n";
        auto h=widen(head);auto payload=data?data->dump():std::string{};
        if(cancelled&&cancelled->load())return r;
        if(!WinHttpSendRequest(request.h,h.c_str(),DWORD(h.size()),payload.empty()?WINHTTP_NO_REQUEST_DATA:payload.data(),DWORD(payload.size()),DWORD(payload.size()),0)||
           !WinHttpReceiveResponse(request.h,nullptr)){r.transport_unavailable=true;return r;}
        DWORD status=0,n=sizeof status;
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))return r;
        DWORD raw_size=0;WinHttpQueryHeaders(request.h,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&raw_size,WINHTTP_NO_HEADER_INDEX);
        if(raw_size&&raw_size<=32768){
          std::wstring raw(raw_size/sizeof(wchar_t),L'\0');
          if(WinHttpQueryHeaders(request.h,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,raw.data(),&raw_size,WINHTTP_NO_HEADER_INDEX)){
            std::string plain(raw.begin(),raw.end());size_t pos=0;
            while(pos<plain.size()){auto end=plain.find("\r\n",pos);if(end==std::string::npos)break;auto line=plain.substr(pos,end-pos+2);if(header_receive(line.data(),1,line.size(),&r)==0)return Reply{};pos=end+2;}
          }else return Reply{};
        } else return r;
        char buffer[16384];DWORD read=0;
        do{
          if(cancelled&&cancelled->load())return Reply{};
          if(!WinHttpReadData(request.h,buffer,sizeof buffer,&read)){r.transport_unavailable=true;return r;}
          if(read&&receive(buffer,1,read,&r.body)!=read)return Reply{};
        }while(read);
        if(!complete_body(r))return Reply{};
        r.status=status;return r;
#else
        Reply r; CURL* c=curl_easy_init();if(!c)return r;
        std::string auth="Authorization: Bearer "+token, url=base+path;
        curl_slist* headers=curl_slist_append(nullptr,auth.c_str());
        headers=curl_slist_append(headers,"Content-Type: application/json");
        std::string epoch_header="X-RIO-Session: "+std::to_string(epoch);if(epoch)headers=curl_slist_append(headers,epoch_header.c_str());
        curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers);
        curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(c,CURLOPT_WRITEDATA,&r.body);
        curl_easy_setopt(c,CURLOPT_HEADERFUNCTION,header_receive);curl_easy_setopt(c,CURLOPT_HEADERDATA,&r);
        curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,500L);curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,timeout);
        curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);
        curl_easy_setopt(c,CURLOPT_NOPROXY,"*");
        if(cancelled){
          curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
          curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,+[](void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t)->int{return static_cast<std::atomic<bool>*>(p)->load()?1:0;});
          curl_easy_setopt(c,CURLOPT_XFERINFODATA,cancelled);
        } // Never route the private loopback token through a proxy.
        std::string body;
        if(data){body=data->dump();curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE,long(body.size()));}
        auto rc=curl_easy_perform(c);
        if(rc==CURLE_OK&&complete_body(r))curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&r.status);
        else r.transport_unavailable=rc==CURLE_COULDNT_CONNECT||rc==CURLE_OPERATION_TIMEDOUT||rc==CURLE_RECV_ERROR||rc==CURLE_SEND_ERROR;
        curl_slist_free_all(headers);curl_easy_cleanup(c);return r;
#endif
    }
}
