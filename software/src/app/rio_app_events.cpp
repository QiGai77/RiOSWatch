// UI-owner event admission, routing, and physical input.
#include "rio_app_internal.h"
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void process(Event e) {
    if (e.epoch != app_state.model.service_epoch)
        return;
    switch (e.action) {
    case RIO_ACT_HOME:
    case RIO_ACT_TASKS:
    case RIO_ACT_APPS:
    case RIO_ACT_CHAT:
    case RIO_ACT_MUSIC:
    case RIO_ACT_DETAIL:
    case RIO_ACT_BACK:
    case RIO_ACT_GALLERY_FOCUS:
    case RIO_ACT_NEXT_TASK:
    case RIO_ACT_PREV_TASK:
    case RIO_ACT_AGENT_SETTINGS:
    case RIO_ACT_WATCH_SETTINGS:
    case RIO_ACT_OPEN_ONBOARDING:
    case RIO_ACT_ISLAND_SETTINGS:
        event_navigation(app_state.model, app_state.view, app_state.tasks, app_state.daily, e);
        break;
    case RIO_ACT_SELECT_TASK:
    case RIO_ACT_SHOTS:
    case RIO_ACT_FILES:
    case RIO_ACT_CONTINUE:
    case RIO_ACT_STOP:
    case RIO_ACT_TASK_RETRY_DRAFT:
    case RIO_ACT_OPEN_ATTACHMENT:
        event_tasks(app_state.model, app_state.view, app_state.tasks, e);
        break;
    case RIO_ACT_CHAT_SEND:
    case RIO_ACT_TALK_START:
    case RIO_ACT_TALK_END:
        event_conversation(app_state.model, app_state.connection, e);
        break;
    case RIO_ACT_PLAY_PAUSE:
    case RIO_ACT_PHONE_ANSWER:
    case RIO_ACT_PHONE_HANGUP:
    case RIO_ACT_NOTIFICATION_READ:
    case RIO_ACT_TRACK_SELECT:
    case RIO_ACT_PLAYLIST:
    case RIO_ACT_TRACK_NEXT:
    case RIO_ACT_TRACK_PREV:
    case RIO_ACT_VOLUME_UP:
    case RIO_ACT_VOLUME_DOWN:
        event_media(app_state.model, e);
        break;
    case RIO_ACT_ISLAND_REJECT:
    case RIO_ACT_APPROVAL_VIEW:
    case RIO_ACT_APPROVAL_SCOPE:
    case RIO_ACT_APPROVE:
    case RIO_ACT_APPROVE_CONFIRM:
    case RIO_ACT_REJECT:
        event_approval(app_state.model, app_state.view, app_state.tasks, e);
        break;
    case RIO_ACT_RECONNECT:
    case RIO_ACT_ONBOARDING_DONE:
    case RIO_ACT_ONBOARDING_PREF:
    case RIO_ACT_TOGGLE_DND:
    case RIO_ACT_MODEL_RESET:
    case RIO_ACT_PROFILE_SYNC:
    case RIO_ACT_ONBOARDING_ACCENT:
        event_settings(app_state.model, app_state.view, app_state.connection, app_state.notices, e);
        break;
    case RIO_ACT_ISLAND_CONTROL:
    case RIO_ACT_ISLAND_PREF:
    case RIO_ACT_ISLAND_ANSWER:
    case RIO_ACT_ISLAND_HANGUP:
    case RIO_ACT_ISLAND_SNOOZE:
    case RIO_ACT_ISLAND_NOTIFICATION_DRAFT:
        event_island(app_state.model, app_state.daily, e);
        break;
    case RIO_ACT_APP_ACTION:
        app_action(app_state.model, app_state.view, app_state.daily, app_state.notices, e.value);
        break;
    }
    app_state.view.dirty = true;
    if (app_state.model.state != RIO_LISTENING && app_state.model.state != RIO_SPEAKING &&
        app_state.model.state != RIO_APPROVAL && app_state.model.state != RIO_THINKING)
        update_background_state();
}
} // namespace rio_app_detail

using namespace rio_app_detail;
extern "C" {
void rio_app_input_crown_click(void) {
    if (app_state.model.device_profile == RIO_PROFILE_WAVESHARE_146) {
        rio_app_dispatch(RIO_ACT_HOME, 0, nullptr);
        return;
    }
    if (app_state.model.page == RIO_ONBOARDING) {
        rio_onboarding_visual_click(app_state.view.view);
        return;
    }
    if (app_state.model.page == RIO_AGENT_SETTINGS) {
        if (!rio_agent_settings_click(app_state.view.view))
            rio_app_dispatch(RIO_ACT_BACK, 0, nullptr);
        return;
    }
    if (app_state.view.svg_view && rio_svg_bridge::crown_click(app_state.view.svg_view))
        return;
    if (app_state.model.page == RIO_HOME && !app_state.view.svg_view &&
        rio_home_island_click(app_state.view.view))
        return;
    if (app_state.model.page == RIO_TYPE) {
        rio_chat_focus_input(app_state.view.view);
        return;
    }
    if (app_state.model.page == RIO_APPS &&
        rio_launcher::catalog(app_state.model.device_profile, rio_local_view().count > 0)
                .index(app_state.model.app_focus) >= 0)
        rio_app_dispatch(RIO_ACT_DETAIL, app_state.model.app_focus, nullptr);
    else if (app_state.model.page == RIO_TASKS && !app_state.model.task_detail_open &&
             app_state.model.selected_task)
        rio_app_dispatch(RIO_ACT_SELECT_TASK, app_state.model.selected_task, nullptr);
    else
        rio_app_dispatch(RIO_ACT_HOME, 0, nullptr);
}
void rio_app_input_crown_turn(int delta) {
    if (delta == 0)
        return;
    if (app_state.view.svg_view && rio_svg_bridge::crown_turn(app_state.view.svg_view, delta))
        return;
    if (app_state.model.page == RIO_ONBOARDING && rio_onboarding_visual_turn(app_state.view.view, delta))
        return;
    if (app_state.model.page == RIO_ONBOARDING) {
        rio_onboarding_visual_click(app_state.view.view);
        return;
    }
    if (app_state.model.page == RIO_AGENT_SETTINGS) {
        rio_agent_settings_turn(app_state.view.view, delta);
        return;
    }
    if (app_state.model.page == RIO_HOME && !app_state.view.svg_view &&
        rio_home_island_turn(app_state.view.view, delta))
        return;
    if (app_state.model.page == RIO_TYPE) {
        rio_chat_scroll(app_state.view.view, delta);
        return;
    }
    if (app_state.model.page == RIO_APP_DETAIL && app_state.model.app == RIO_APP_LOCAL_MUSIC) {
        rio_local_command(delta > 0 ? 3 : 2);
        return;
    }
    if (app_state.model.page == RIO_DOCUMENTS) {
        rio_documents_turn(delta);
        return;
    }
    if (app_state.model.page == RIO_APPS) {
        rio_app_dispatch(
            delta > 0 ? RIO_ACT_NEXT_TASK : RIO_ACT_PREV_TASK,
            uint32_t(delta > 0 ? std::min(delta, rio_launcher::catalog(app_state.model.device_profile,
                                                                       rio_local_view().count > 0)
                                                     .count)
                               : -std::max(delta, -rio_launcher::catalog(app_state.model.device_profile,
                                                                         rio_local_view().count > 0)
                                                       .count)),
            nullptr);
    } else if (app_state.model.page == RIO_TASKS) {
        rio_app_dispatch(delta > 0 ? RIO_ACT_NEXT_TASK : RIO_ACT_PREV_TASK, 0, nullptr);
    } else
        rio_app_dispatch(delta > 0 ? RIO_ACT_VOLUME_UP : RIO_ACT_VOLUME_DOWN, 0, nullptr);
}
void rio_app_input_plus(void) {
    if (app_state.model.page == RIO_APPROVAL_DETAIL)
        return;
    if (app_state.model.page == RIO_APPS)
        rio_app_dispatch(RIO_ACT_PREV_TASK, 0, nullptr);
    else
        rio_app_dispatch((app_state.model.page == RIO_HOME || app_state.model.page == RIO_TASKS)
                             ? RIO_ACT_CONTINUE
                             : RIO_ACT_VOLUME_UP,
                         app_state.model.selected_task, nullptr);
}
void rio_app_input_minus(void) {
    if (app_state.model.page == RIO_TYPE && app_state.model.chat_busy)
        rio_app_dispatch(RIO_ACT_STOP, 0, nullptr);
    else if (app_state.model.page == RIO_APPS)
        rio_app_dispatch(RIO_ACT_NEXT_TASK, 0, nullptr);
    else if (app_state.model.page == RIO_APPROVAL_DETAIL) {
    } // never approve/reject with +/-
    else if (app_state.model.page == RIO_HOME || app_state.model.page == RIO_TASKS) {
        const uint32_t captured = (app_state.model.conversation_active || app_state.model.speech_active ||
                                   app_state.model.state == RIO_SPEAKING)
                                      ? 0
                                      : app_state.model.selected_task;
        if (captured || app_state.model.conversation_active || app_state.model.speech_active ||
            app_state.model.state == RIO_SPEAKING)
            rio_app_dispatch(RIO_ACT_STOP, captured, nullptr);
    } else
        rio_app_dispatch(RIO_ACT_VOLUME_DOWN, 0, nullptr);
}
void rio_app_input_talk(bool pressed) {
    rio_app_dispatch(pressed ? RIO_ACT_TALK_START : RIO_ACT_TALK_END, 0, nullptr);
}
}
