#include "rio_local_music.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace {
const RioLocalTrack* list=nullptr;
unsigned total=0,selected=0;
RioAudioOutput sink{};
FILE* file=nullptr;
uint32_t samples=0,cursor=0;
bool active=false;
// One bounded atomic FIFO couples pending commands with speaker ownership.
// Playback requested during a blocking voice/alert operation is discarded
// at submission, not deferred until the shared worker eventually wakes.
constexpr unsigned command_mask=7,queue_bits=24,queue_mask=(1u<<queue_bits)-1,preempted_bit=1u<<31;
std::atomic<unsigned> command{0},position{0},duration{0},index_now{0};
std::atomic<RioPlayState> state{RioPlayState::Missing};

uint32_t le(const uint8_t* p){
 return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
void close_stream(bool abort){
 if(active)sink.end(sink.ctx,abort);
 if(file)fclose(file);
 file=nullptr;active=false;
}
void fail(){
 close_stream(true);cursor=samples=0;duration=0;position=0;state=RioPlayState::Error;
}
bool open_stream(){
 file=fopen(list[selected].path,"rb");
 uint8_t h[44];
 if(!file||fread(h,1,sizeof h,file)!=sizeof h||memcmp(h,"RIFF",4)||
    memcmp(h+8,"WAVEfmt ",8)||le(h+16)!=16||le(h+20)!=0x10001||
    le(h+24)!=24000||le(h+28)!=48000||le(h+32)!=0x100002||memcmp(h+36,"data",4))return false;
 const uint32_t bytes=le(h+40);
 if(!bytes||bytes%2||bytes>128u*1024*1024||le(h+4)!=bytes+36||
    fseek(file,0,SEEK_END)||ftell(file)!=long(bytes+44))return false;
 samples=bytes/2;
 if(cursor>=samples)cursor=0;
 if(fseek(file,44+2*cursor,SEEK_SET))return false;
 active=sink.begin(sink.ctx,24000,samples-cursor);
 if(!active)return false;
 duration=samples/24;position=cursor/24;state=RioPlayState::Playing;
 return true;
}
}

bool rio_local_configure(const RioLocalTrack* tracks,size_t n,RioAudioOutput output){
 if(total||!tracks||!n||n>32||!output.begin||!output.write||!output.end)return false;
 for(size_t i=0;i<n;i++){
  auto& t=tracks[i];
  if(!t.path||!*t.path||!t.title||!t.artist||t.lines>512||(t.lines&&!t.lyrics))return false;
  for(size_t j=0;j<t.lines;j++)
   if(!t.lyrics[j].text||(j&&t.lyrics[j-1].ms>t.lyrics[j].ms))return false;
 }
 list=tracks;total=n;sink=output;state=RioPlayState::Ready;return true;
}

void rio_local_command(unsigned op){
 if(!total||!op||op>4)return;
 unsigned prior=command.load();
 for(;;){
  const unsigned pending=prior&queue_mask;
  // Stop supersedes all pending ordinary taps. No delayed resume may
  // cross it, even if the queue was saturated before owner Stop.
  if(op==4){if(command.compare_exchange_weak(prior,(prior&preempted_bit)|4u))return;continue;}
  if((pending&command_mask)==4||(op==1&&(prior&preempted_bit)))return;
  unsigned shift=0;while(shift<queue_bits&&((pending>>shift)&command_mask))shift+=3;
  if(shift==queue_bits)return; // fixed eight-entry storage; no allocation
  if(command.compare_exchange_weak(prior,prior|(op<<shift)))return;
 }
}
static unsigned take_command(bool preempt){
 unsigned prior=command.load();
 for(;;){
  unsigned pending=prior&queue_mask;
  if(preempt){
   // Reject every queued play toggle before yielding the worker to
   // voice/alert. Navigation can still be applied without the DAC.
   unsigned kept=0,shift=0;
   for(;pending;pending>>=3){unsigned op=pending&command_mask;if(op!=1){kept|=op<<shift;shift+=3;}}
   pending=kept;
  }
  const unsigned op=pending&command_mask;
  const unsigned next=(preempt?preempted_bit:0)|(pending>>3);
  if(command.compare_exchange_weak(prior,next))return op;
 }
}

void rio_local_poll(bool preempt){
 if(!total)return;
 unsigned op=take_command(preempt);
 if(op==4){close_stream(true);cursor=0;position=0;state=RioPlayState::Ready;return;}
 // Navigation is safe even while voice or a local alert owns the speaker.
 // Apply it without opening the DAC or deferring a playback command.
 if(op==2||op==3){
  bool resume=active&&!preempt;close_stream(true);cursor=0;position=duration=0;
  selected=(selected+(op==3?1:total-1))%total;
  index_now=selected;state=RioPlayState::Ready;
  if(!resume)return;
  op=1;
 }
 if(preempt||(op==1&&active)){
  if(active){close_stream(true);state=RioPlayState::Paused;}
  return;
 }
 if(op==1&&!open_stream()){fail();return;}
 if(!active)return;
 int16_t pcm[512];
 size_t count=std::min<uint32_t>(512,samples-cursor);
 if(fread(pcm,2,count,file)!=count||!sink.write(sink.ctx,pcm,count)){fail();return;}
 cursor+=count;position=cursor/24;
 if(cursor==samples){
  close_stream(false);cursor=0;
  if(selected+1<total){index_now=++selected;position=duration=0;if(!open_stream())fail();}
  else state=RioPlayState::Ended;
 }
}
void rio_local_shutdown(){rio_local_command(4);rio_local_poll(true);}
RioLocalMusicView rio_local_view(){
 RioLocalMusicView v{nullptr,"",state.load(),position.load(),duration.load(),index_now.load(),total,bool(command.load()&preempted_bit)};
 if(v.index>=total)return v;
 v.track=&list[v.index];
 size_t lo=0,hi=v.track->lines;
 while(lo<hi){
  size_t mid=(lo+hi)/2;
  if(v.track->lyrics[mid].ms<=v.position_ms)lo=mid+1;else hi=mid;
 }
 if(lo)v.lyric=v.track->lyrics[lo-1].text;
 return v;
}
