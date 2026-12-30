// Navigation and page lifecycle intents. UI owner only.
// App catalog/profile eligibility is checked before navigation. Back restores
// nested settings, documents or previews without dispatching network work.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
static void choose_adjacent(RioModel &model, ViewState &view, int delta) {
    if (!model.task_count)
        return;
    int idx = 0;
    for (int i = 0; i < model.task_count; i++)
        if (model.tasks[i].id == model.selected_task)
            idx = i;
    idx = (idx + delta + model.task_count) % model.task_count;
    model.selected_task = model.tasks[idx].id;
    view.dirty = true;
}
static void gallery_focus(RioModel &model, int direction) {
    const auto &apps = rio_launcher::catalog(model.device_profile, rio_local_view().count > 0);
    const int n = apps.count;
    int index = apps.index(model.app_focus);
    // A rotary burst advances the actual number of detents, not only its sign.
    if (index < 0)
        index = direction > 0 ? -1 : 0;
    int step = direction % n;
    index = (index + step + n) % n;
    model.app_focus = apps.order[index];
}

void event_navigation(RioModel &model, ViewState &view, TaskState &tasks, DailyState &daily, Event e) {
    switch (e.action) {
    case RIO_ACT_HOME:
        go(RIO_HOME);
        break;
    case RIO_ACT_TASKS:
        model.selected_task = 0;
        model.task_detail_open = false;
        go(RIO_TASKS);
        break;
    case RIO_ACT_APPS:
        model.app_focus = 255;
        go(RIO_APPS);
        break;
    case RIO_ACT_CHAT:
        go(RIO_TYPE);
        break;
    case RIO_ACT_MUSIC:
        model.app = RIO_APP_MUSIC;
        go(RIO_MUSIC);
        break;
    case RIO_ACT_DETAIL:
        if (model.device_profile == RIO_PROFILE_WAVESHARE_146 &&
            !rio_launcher::catalog(model.device_profile, rio_local_view().count > 0)
                 .supports(e.value))
            break;
        if (model.page == RIO_APPS &&
            rio_launcher::catalog(model.device_profile, rio_local_view().count > 0)
                    .index(e.value) >= 0)
            model.app_focus = uint8_t(e.value);
        if (e.value == RIO_APP_SETTINGS && model.page == RIO_APPS) {
            view.agent_return_page = RIO_APPS;
            go(RIO_AGENT_SETTINGS);
            break;
        }
        if (model.app == RIO_APP_HEALTH_HISTORY) {
            daily.fitness.health_action(4);
            model.fitness = daily.fitness.view();
        }
        if (e.value == RIO_APP_MINI_APPS) {
            model.app = RIO_APP_MINI_APPS;
            go(RIO_MINI_APPS);
            rio_miniapps_enter(doc_back, nullptr);
            break;
        }
        if (e.value == RIO_APP_FILES) {
            model.app = RIO_APP_FILES;
            view.document_from_attachment = false;
            go(RIO_DOCUMENTS);
            rio_documents_enter(model.online ? model.service_epoch : 0, doc_dispatch,
                                doc_back, nullptr);
            break;
        }
        if (e.value <= RIO_APP_HEALTH_HISTORY || e.value == RIO_APP_PHONE || e.value == RIO_APP_LOCAL_MUSIC ||
            e.value == RIO_APP_CONNECTORS || e.value == RIO_APP_SKILLS || e.value == RIO_APP_AUTOMATIONS) {
            model.flashlight = false;
            model.app = (RioApp)e.value;
            go(model.app == RIO_APP_MUSIC ? RIO_MUSIC : RIO_APP_DETAIL);
        }
        break;
    case RIO_ACT_BACK:
        if (rio_agent_settings_shortcut(model) && rio_agent_settings_back(view.view))
            break;
        if (model.page == RIO_AGENT_SETTINGS) {
            if (!rio_agent_settings_back(view.view))
                go(view.agent_return_page);
            break;
        }
        if (model.page == RIO_ONBOARDING) {
            if (!rio_onboarding_visual_back(view.view))
                go(RIO_HOME);
            break;
        }
        if (model.page == RIO_ISLAND_SETTINGS) {
            go(RIO_HOME);
            break;
        }
        if (model.page == RIO_MINI_APPS) {
            if (!rio_miniapps_back())
                go(RIO_APPS);
            break;
        }
        if (model.page == RIO_DOCUMENTS) {
            if (!rio_documents_back())
                go(view.document_from_attachment ? RIO_ATTACHMENTS : RIO_APPS);
            break;
        }
        if (model.page == RIO_APPROVAL_DETAIL)
            go(RIO_TASKS);
        else if (model.page == RIO_ATTACHMENTS && tasks.preview_id) {
            clear_preview();
            view.dirty = true;
        } else if (model.page == RIO_ATTACHMENTS)
            go(RIO_TASKS);
        else if (model.page == RIO_APP_DETAIL || model.page == RIO_MUSIC)
            go(RIO_APPS);
        else
            go(RIO_HOME);
        break;
    case RIO_ACT_GALLERY_FOCUS:
        if (model.page == RIO_APPS &&
            rio_launcher::catalog(model.device_profile, rio_local_view().count > 0)
                    .index(e.value) >= 0) {
            model.app_focus = uint8_t(e.value);
            view.dirty = true;
        }
        break;
    case RIO_ACT_NEXT_TASK:
        if (model.page == RIO_APPS) {
            gallery_focus(model, int(std::min<uint32_t>(
                e.value ? e.value : 1,
                rio_launcher::catalog(model.device_profile, rio_local_view().count > 0).count)));
        } else
            choose_adjacent(model, view, 1);
        break;
    case RIO_ACT_PREV_TASK:
        if (model.page == RIO_APPS) {
            gallery_focus(model, -int(std::min<uint32_t>(
                e.value ? e.value : 1,
                rio_launcher::catalog(model.device_profile, rio_local_view().count > 0).count)));
        } else
            choose_adjacent(model, view, -1);
        break;
    case RIO_ACT_AGENT_SETTINGS:
        view.agent_return_page = model.page == RIO_APPS ? RIO_APPS : RIO_HOME;
        go(RIO_AGENT_SETTINGS);
        break;
    case RIO_ACT_WATCH_SETTINGS:
        model.app = RIO_APP_SETTINGS;
        go(RIO_APP_DETAIL);
        break;
    case RIO_ACT_OPEN_ONBOARDING:
        go(RIO_ONBOARDING);
        break;
    case RIO_ACT_ISLAND_SETTINGS:
        go(RIO_ISLAND_SETTINGS);
        break;
    default:
        break;
    }
}
}
