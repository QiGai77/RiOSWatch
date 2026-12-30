// Remote media, notification and phone intents. UI owner only.
// Check live watch-service status, current call sequence and visible item IDs
// before enqueueing; do not optimistically claim a remote action succeeded.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void event_media(RioModel &model, Event e) {
    switch (e.action) {
    case RIO_ACT_PLAY_PAUSE:
        if (model.demo)
            model.playing = !model.playing;
        else if (model.watch_services.music_status == RIO_DATA_AVAILABLE)
            request(e.action, 0);
        break;
    case RIO_ACT_PHONE_ANSWER:
    case RIO_ACT_PHONE_HANGUP:
        if (model.online && !model.demo && model.page == RIO_APP_DETAIL &&
            model.app == RIO_APP_PHONE && e.value == model.watch_services_seq &&
            (e.action == RIO_ACT_PHONE_ANSWER ? rio_phone_can_answer(&model.watch_services.phone)
                                              : rio_phone_can_hangup(&model.watch_services.phone)))
            request(e.action, e.value);
        break;
    case RIO_ACT_NOTIFICATION_READ:
        if (model.page == RIO_APP_DETAIL && model.app == RIO_APP_NOTIFICATIONS &&
            model.watch_services.notifications_status == RIO_DATA_AVAILABLE)
            for (unsigned i = 0; i < model.watch_services.notification_count; ++i) {
                const auto &n = model.watch_services.notifications[i];
                if (n.id == e.value && !n.read) {
                    request(e.action, e.value);
                    break;
                }
            }
        break;
    case RIO_ACT_TRACK_SELECT:
        if (model.page == RIO_MUSIC &&
            model.watch_services.music_status == RIO_DATA_AVAILABLE)
            for (unsigned i = 0; i < model.watch_services.playlist_count; ++i)
                if (model.watch_services.playlist[i].id == e.value) {
                    request(e.action, e.value);
                    break;
                }
        break;
    case RIO_ACT_PLAYLIST:
        if (model.page == RIO_HOME) {
            model.app = RIO_APP_MUSIC;
            go(RIO_MUSIC);
        } else
            request(e.action, 0);
        break;
    case RIO_ACT_TRACK_NEXT:
    case RIO_ACT_TRACK_PREV:
        if (model.watch_services.music_status == RIO_DATA_AVAILABLE)
            request(e.action, 0);
        break;
    case RIO_ACT_VOLUME_UP:
        if (model.page == RIO_MUSIC && !model.demo) {
            if (model.watch_services.music_status == RIO_DATA_AVAILABLE &&
                model.watch_services.music_volume <= 100)
                request(e.action, std::min<int>(100, model.watch_services.music_volume + 10));
            break;
        }
        model.volume = (uint8_t)std::min<int>(100, model.volume + 10);
        request(e.action, model.volume);
        break;
    case RIO_ACT_VOLUME_DOWN:
        if (model.page == RIO_MUSIC && !model.demo) {
            if (model.watch_services.music_status == RIO_DATA_AVAILABLE &&
                model.watch_services.music_volume <= 100)
                request(e.action, std::max<int>(0, model.watch_services.music_volume - 10));
            break;
        }
        model.volume = (uint8_t)std::max<int>(0, model.volume - 10);
        request(e.action, model.volume);
        break;
    default:
        break;
    }
}
}
