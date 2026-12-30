// Reconnection, onboarding and configuration intents. UI owner only.
// Profile sync is epoch-bound. DND revokes pending notice wake; setting changes
// are local projection until the existing authenticated sync acknowledges them.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void event_settings(RioModel &model, ViewState &view, ConnectionState &connection, NoticeState &notices, Event e) {
    switch (e.action) {
    case RIO_ACT_RECONNECT:
        if (!model.online && !model.demo &&
            (!connection.last_reconnect_request ||
             lv_tick_elaps(connection.last_reconnect_request) >= 1000)) {
            connection.reconnect_requested = true;
            connection.last_reconnect_request = lv_tick_get() | 1u;
        }
        break;
    case RIO_ACT_ONBOARDING_DONE:
        if (model.page == RIO_ONBOARDING) {
            model.onboarding_done = true;
            go(RIO_HOME);
        }
        break;
    case RIO_ACT_ONBOARDING_PREF:
        if (model.page == RIO_ONBOARDING) {
            unsigned v = e.value, l = v & 3, n = (v >> 2) & 3, p = (v >> 4) & 3, t = (v >> 6) & 3,
                     voice = (v >> 8) & 1;
            if (!(v >> 9) && l < 3 && n < 3 && p < 3 && t < 3) {
                model.ui_language = l;
                model.ui_name = n;
                model.ui_persona = p;
                model.ui_tone = t;
                model.ui_voice = voice;
                model.profile_configured = true;
                model.profile_pending_sync = true;
                connection.profile_sync_epoch = 0;
            }
        }
        break;
    case RIO_ACT_TOGGLE_DND:
        if (model.page == RIO_AGENT_SETTINGS) {
            model.dnd = !model.dnd;
            if (model.dnd) {
                notices.notice_banner_ms = 0;
                notices.notice_wake_pending = false;
                model.offline_ringing = false;
            }
        }
        break;
    case RIO_ACT_MODEL_RESET:
        if (model.page == RIO_AGENT_SETTINGS)
            rio_app_profile("reset");
        break;
    case RIO_ACT_PROFILE_SYNC:
        if (model.profile_configured) {
            model.profile_pending_sync = true;
            connection.profile_sync_epoch = 0;
        }
        break;
    case RIO_ACT_ONBOARDING_ACCENT:
        if (model.page == RIO_ONBOARDING && e.value < 6) {
            rio_theme::choice = uint8_t(2 * e.value + rio_theme::light());
            view.dirty = true;
        }
        break;
    default:
        break;
    }
}
}
