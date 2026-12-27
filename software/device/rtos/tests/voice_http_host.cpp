#include "rio_voice_http.h"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <limits>
#include <string>
struct Io {
 std::string wire;size_t pos=0,fragment=256,stall_after=SIZE_MAX;
 uint32_t tick=0,start=0,release_at=0,stop_at=UINT32_MAX;bool keep_open=false;
 uint32_t now() const{return start+tick;}
 bool cancelled()const{return tick>=stop_at;}
 int available()const{return tick<release_at||pos>=stall_after?0:int(std::min(fragment,wire.size()-pos));}
 bool connected()const{return keep_open||pos<wire.size();}
 void wait(){tick+=5;}
 int read(uint8_t* out,size_t n){n=std::min(n,size_t(available()));std::memcpy(out,wire.data()+pos,n);pos+=n;return int(n);}
};
int main(){
 const std::string h="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 4\r\n\r\n";
 uint8_t body[32]{};RioVoiceHttpResponse r{};r.data=body;r.capacity=sizeof body;
 auto run=[&](Io& io,bool tts=false,uint32_t timeout=45000){bool ok=rio_voice_http::receive(io,r,tts,timeout);if(!ok)assert(r.used==0);return ok;};
 for(size_t fragment:{size_t(1),size_t(7),size_t(256)}){Io io{h+"data"};io.fragment=fragment;assert(run(io)&&r.used==4&&std::memcmp(body,"data",4)==0);}
 { Io io{h+"data"};io.release_at=20;io.stop_at=15;assert(!run(io)&&io.tick==15&&io.pos==0); }
 { Io io{h+"data"};io.fragment=1;io.stall_after=h.size()+2;io.stop_at=25;assert(!run(io)&&io.tick==25&&io.pos==h.size()+2); }
 { Io io{h+"data"};io.release_at=10000;io.start=UINT32_MAX-5;assert(!run(io,false,20)&&io.tick==20); }
 { Io io{h+"dat"};assert(!run(io)); }
 for(auto value:{"0","999999999999999","33","4,4","-1"}){Io io{std::string("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: ")+value+"\r\n\r\ndata"};assert(!run(io));}
 for(auto field:{"Content-Length: 4\r\n","Transfer-Encoding: chunked\r\n","Content-Encoding: gzip\r\n","Content-Type: text/plain\r\n"," folded: invalid\r\n"}){Io io{h.substr(0,h.size()-2)+field+"\r\ndata"};assert(!run(io));}
 { Io io{"HTTP/1.1 302 Found\r\nLocation: https://invalid.example/\r\nContent-Length: 4\r\nContent-Type: application/json\r\n\r\ndata"};assert(!run(io)); }
 { Io io{"HTTP/1.1 200 OK\nContent-Type: application/json\r\nContent-Length: 4\r\n\r\ndata"};assert(!run(io)); }
 { Io io{h.substr(0,h.size()-2)+"Long: "+std::string(600,'x')+"\r\n\r\ndata"};assert(!run(io)); }
 { Io io{h+"data"};assert(!run(io,true)); }
 { Io io{"HTTP/1.0 200 OK\r\ncOnTeNt-TyPe: audio/L16\r\nContent-Length: 4\r\nX-SHA256: "+std::string(64,'a')+"\r\nX-Sample-Rate: 24000\r\nX-Channels: 1\r\nX-Bits-Per-Sample: 16\r\n\r\ndata"}; assert(run(io,true)&&r.sample_rate==24000&&r.channels==1&&r.bits==16&&std::strlen(r.sha256)==64); }
 std::cout<<"Voice HTTP: bounded framing, segmented reads, pre-header/body cancellation and wrap-safe deadline PASS\n";
}
