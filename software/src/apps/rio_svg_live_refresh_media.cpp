// Media, calls and notification presentation. Enable controls only for currently available services and identities; commands are queued by the owning event module.
// UI owner only; the model is read-only.
#include "rio_svg_live_refresh_domains.h"

namespace rio_svg_live_apps {
void refresh_media(View *v, const RioModel &m) {
    const auto &s = m.watch_services;
    switch (m.app) {
    case RIO_APP_MUSIC:
    case RIO_APP_LOCAL_MUSIC: {
        bool playing = false, source_available = false, speaker_busy = false;
        uint32_t pos = 0, dur = 0;
        if (m.app == RIO_APP_LOCAL_MUSIC) {
            auto l = rio_local_view();
            playing = l.state == RioPlayState::Playing;
            speaker_busy = l.speaker_busy;
            if (l.track) {
                source_available = true;
                txt(v->primary, l.track->title);
                txt(v->detail, speaker_busy                     ? "Speaker busy"
                               : l.state == RioPlayState::Error ? "Audio read failed"
                                                                : l.track->artist);
                pos = l.position_ms;
                dur = l.duration_ms;
            } else {
                txt(v->primary, "No local track");
                txt(v->detail, "Add authorized local audio");
            }
        } else if (s.music_status == RIO_DATA_AVAILABLE && s.music_selected_valid) {
            source_available = m.online && !m.demo;
            playing = s.music_playing;
            txt(v->primary, s.music_selected.title);
            txt(v->detail, s.music_selected.artist);
            dur = s.music_selected.duration_ms;
            if (s.music_position_ms >= 0)
                pos = uint32_t(s.music_position_ms);
        } else {
            txt(v->primary, "No music source");
            txt(v->detail, "Connect music service");
        }
        lv_arc_set_value(v->ring, dur ? int(std::min<uint64_t>(100, uint64_t(pos) * 100 / dur)) : 0);
        txt(v->ct[1], playing ? "Pause" : "Play");
        if (m.device_profile == RIO_PROFILE_WAVESHARE_146)
            for (unsigned i = 0; i < 4; i++)
                enable(v->ctrl[i], rio_music_control_enabled(source_available, i == 1, speaker_busy));
        break;
    }
    case RIO_APP_PHONE: {
        const auto &f = s.phone;
        txt(v->primary, f.state == RIO_CALL_RINGING  ? "Incoming call"
                        : f.state == RIO_CALL_ACTIVE ? "Call active"
                        : f.connected                ? "Phone connected"
                                                     : "Phone unavailable");
        txt(v->detail, f.connected ? "Paired phone" : "Pair in companion");
        txt(v->caption, f.pending ? "Waiting for phone" : f.control ? "Controls available" : "");
        enable(v->ctrl[0], rio_phone_can_answer(&f));
        enable(v->ctrl[1], rio_phone_can_hangup(&f));
        break;
    }
    default:
        break;
    }
}
}
