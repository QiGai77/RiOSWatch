#pragma once
#include <stdint.h>
#include <stddef.h>

// Only board-selected, immutable tracks. Files are opened by the audio task.
struct RioLyric { uint32_t ms; const char* text; };
struct RioLocalTrack {
 const char* path;
 const char* title;
 const char* artist;
 const void* cover; // optional immutable lv_image_dsc_t, 72x72
 const RioLyric* lyrics;
 size_t lines;
};
struct RioAudioOutput {
 void* ctx;
 bool (*begin)(void*,uint32_t,size_t);
 bool (*write)(void*,const int16_t*,size_t);
 void (*end)(void*,bool);
};
enum class RioPlayState:uint8_t { Missing, Ready, Playing, Paused, Ended, Error };
struct RioLocalMusicView {
 const RioLocalTrack* track;
 const char* lyric;
 RioPlayState state;
 uint32_t position_ms,duration_ms;
 unsigned index,count;
 bool speaker_busy; // another voice/alert owner has the shared output
};
// Shared presentation policy: a busy shared speaker blocks only Play/Pause.
inline constexpr bool rio_music_control_enabled(bool source_available, bool toggle, bool speaker_busy) {
    return source_available && (!toggle || !speaker_busy);
}
bool rio_local_configure(const RioLocalTrack*,size_t,RioAudioOutput);
void rio_local_poll(bool preempt);
void rio_local_shutdown();
void rio_local_command(unsigned op); // 1 toggle, 2 previous, 3 next, 4 stop
RioLocalMusicView rio_local_view();
