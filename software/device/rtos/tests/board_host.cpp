#include "rio_board_bsp.h"
#include <cassert>
#include <vector>
#include <cstdio>
struct Capture {std::vector<RioBoardInput> e;};
bool add(void* c,RioBoardInput e){((Capture*)c)->e.push_back(e);return true;}
unsigned count(Capture& c,RioBoardEvent k,int v=0){unsigned n=0;for(auto e:c.e)if(e.kind==k&&e.value==v)++n;return n;}
int main(){
 RioBoardConditioner b{};RioBoardInputConfig cfg{};assert(rio_board_conditioner_init(&b,cfg));
 Capture c{};RioRawInput s{};auto step=[&](uint32_t ms){rio_board_conditioner_poll(&b,s,ms,add,&c);};
 // Held crown on boot ignored until real release; bounce ignored.
 s.crown_down=true;step(0);step(1000);assert(!count(c,RioBoardEvent::Ptt,1));
 s.crown_down=false;step(1050);step(1080);assert(!count(c,RioBoardEvent::CrownClick));
 s.crown_down=true;step(1100);s.crown_down=false;step(1105);step(1150);
 assert(!count(c,RioBoardEvent::CrownClick));
 s.crown_down=true;step(1200);step(1230);s.crown_down=false;step(1280);step(1310);
 assert(count(c,RioBoardEvent::CrownClick)==1);
 s.crown_down=true;step(1400);step(1430);step(2010);assert(count(c,RioBoardEvent::Ptt,1)==1);
 s.minus_down=true;step(2020);step(2050);assert(count(c,RioBoardEvent::Minus)==1&&count(c,RioBoardEvent::Ptt,0)==1);
 s.crown_down=false;s.minus_down=false;step(2090);step(2120);assert(count(c,RioBoardEvent::CrownClick)==1);
 // Full valid quadrature sequence + invalid skipped edge.
 s.encoder_a=true;step(2130);s.encoder_b=true;step(2135);s.encoder_a=false;step(2140);s.encoder_b=false;step(2145);
 assert(count(c,RioBoardEvent::CrownTurn,1)==1);
 s.encoder_a=s.encoder_b=true;step(2150);s.encoder_a=s.encoder_b=false;step(2155);assert(count(c,RioBoardEvent::CrownTurn,1)==1);
 unsigned wake=count(c,RioBoardEvent::Wake);
 // Measured gesture: arm at sideways 1g, three upright samples, cooldown prevents repeated triggers.
 s.motion_sample=true;s.motion_valid=true;s.gx=1;s.gz=0;step(4000);s.gx=0;s.gz=1;step(4030);s.motion_sample=false;step(4040);s.motion_sample=true;step(4060);s.motion_sample=false;step(4070);s.motion_sample=true;step(4090);
 assert(count(c,RioBoardEvent::Wake)==wake+1);
 step(4120);step(4200);assert(count(c,RioBoardEvent::Wake)==wake+1);
 s.motion_valid=false;step(5000);s.motion_valid=true;s.gz=2;step(6000);assert(count(c,RioBoardEvent::Wake)==wake+2);
 puts("PASS real hardware-neutral input conditioning: boot/straps held, debounce, short/long/stop, quadrature, raise/shake cooldown");
}
