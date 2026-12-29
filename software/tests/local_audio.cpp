#include "rio_local_music.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d failed\n",__LINE__);return 1;}}while(0)
static unsigned received,starts;
static bool broken;
static bool begin(void*,uint32_t rate,size_t n){++starts;return rate==24000&&n;}
static bool write_pcm(void*,const int16_t* data,size_t count){
 if(broken||count>512)return false;
 for(size_t i=0;i<count;i++)if(data[i]!=0)return false;
 received+=count;return true;
}
static void end(void*,bool){}
int main(int argc,char**argv){
 CHECK(argc==3);
 const RioLyric lyrics[]={{0,"start"},{30,"later"}};
 const RioLocalTrack tracks[]={{argv[1],"First","",nullptr,lyrics,2},{argv[1],"Second","",nullptr,nullptr,0},{argv[2],"Broken","",nullptr,nullptr,0}};
 CHECK(!rio_local_configure(tracks,3,{}));
 CHECK(rio_local_configure(tracks,3,{nullptr,begin,write_pcm,end}));
 auto cmd=[](unsigned op){rio_local_command(op);rio_local_poll(false);};
 cmd(1);CHECK(received==512&&rio_local_view().duration_ms==50);
 rio_local_poll(false);CHECK(!strcmp(rio_local_view().lyric,"later"));
 rio_local_poll(true);CHECK(rio_local_view().state==RioPlayState::Paused);
 rio_local_poll(false); // speaker owner released before explicit user resume
 cmd(1);CHECK(received==1200&&rio_local_view().index==1);
 cmd(1);CHECK(rio_local_view().state==RioPlayState::Paused);
 cmd(3);cmd(1);CHECK(rio_local_view().state==RioPlayState::Error);
 cmd(2);broken=true;cmd(1);CHECK(rio_local_view().state==RioPlayState::Error);
 broken=false;cmd(1);rio_local_command(3);cmd(4);CHECK(rio_local_view().state==RioPlayState::Ready);
 // The shared speaker may belong to voice or an alarm; track navigation
 // must still work without starting the DAC or queueing unexpected playback.
 CHECK(rio_local_view().index==1);
 auto before=received,started=starts;
 rio_local_command(3);rio_local_poll(true);
 CHECK(rio_local_view().index==2&&rio_local_view().state==RioPlayState::Ready);
 rio_local_command(2);rio_local_poll(true);
 CHECK(rio_local_view().index==1&&received==before&&starts==started);
 rio_local_command(1);rio_local_poll(true);
 rio_local_poll(false);
 CHECK(rio_local_view().state==RioPlayState::Ready&&received==before&&starts==started);
 // During a blocking voice HTTP operation the audio worker is not polling.
 // A play tap while another owner has the speaker cannot become deferred play
 // after that operation ends, even if no intermediate poll observes the tap.
 rio_local_poll(true);rio_local_command(1);rio_local_poll(false);
 CHECK(rio_local_view().state==RioPlayState::Ready&&received==before&&starts==started);
 cmd(1);CHECK(rio_local_view().state==RioPlayState::Playing);
 rio_local_command(2);rio_local_poll(true);
 CHECK(rio_local_view().index==0&&rio_local_view().state==RioPlayState::Ready);
 // Two ordinary track taps can arrive before the audio worker polls.
 // Both must be delivered in order, without opening a track while paused.
 const auto rapid_starts=starts;
 rio_local_command(3);rio_local_command(3);rio_local_poll(false);rio_local_poll(false);
 CHECK(rio_local_view().index==2&&rio_local_view().state==RioPlayState::Ready&&starts==rapid_starts);
 // Full queue may drop excess normal taps but owner Stop supersedes
 // all eight entries. A subsequent toggle before Stop is consumed
 // cannot become an unintended resume.
 for(int i=0;i<16;++i)rio_local_command(2);
 rio_local_command(4);rio_local_command(1);for(int i=0;i<10;++i)rio_local_poll(false);
 CHECK(rio_local_view().index==2&&rio_local_view().state==RioPlayState::Ready&&starts==rapid_starts);
 // Queued play behind navigation must not survive a preemption, but
 // navigation itself is applied in order even without speaker access.
 rio_local_command(2);rio_local_command(1);rio_local_command(2);
 rio_local_poll(true);rio_local_poll(false);rio_local_poll(false);
 CHECK(rio_local_view().index==0&&rio_local_view().state==RioPlayState::Ready&&starts==rapid_starts);
 rio_local_shutdown();
 puts("PASS PCM file streaming, timed text, preemption, resume, next, corrupt input, sink failure and stop");
}
