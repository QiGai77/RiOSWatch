// Single LVGL page lifecycle. Recreate or refresh existing views, then update overlays.
// Keep the approval and preview lifecycles under the same UI owner.
#include "rio_app_view_contract.h"

namespace rio_app_detail {
void render() {
    if (!app_state.view.host)
        return;
    static uint8_t painted_theme = 255;
    static bool painted_locale = false;
    bool locale_changed = painted_locale != rio_ui_i18n::enabled();
    painted_locale = rio_ui_i18n::enabled();
    bool changed = painted_theme != rio_theme::choice;
    if (changed || !app_state.view.view) {
        lv_obj_set_style_bg_color(app_state.view.host, rio_theme::color(0), 0);
        lv_obj_set_style_text_font(app_state.view.host, rio_ui_fonts::text(16), 0);
        painted_theme = rio_theme::choice;
    }
    bool new_view = locale_changed || (changed && app_state.model.page != RIO_ONBOARDING) ||
                    !app_state.view.view || app_state.view.rendered != app_state.model.page ||
                    ((app_state.model.page == RIO_APP_DETAIL || app_state.model.page == RIO_MUSIC) &&
                     app_state.model.app != app_state.view.rendered_app);
    if ((app_state.model.page == RIO_ATTACHMENTS || app_state.model.page == RIO_APPROVAL_DETAIL) &&
        app_state.view.dirty)
        new_view = true;
    const unsigned svg_choice = rio_svg_bridge::select(app_state.model);
    if (app_state.view.svg_view && rio_svg_bridge::held(app_state.view.svg_view)) {
        rio_svg_bridge::refresh(app_state.view.svg_view, app_state.model);
        sync_alert();
        return;
    }
    if ((app_state.view.svg_view && rio_svg_bridge::index(app_state.view.svg_view) != svg_choice) ||
        (!app_state.view.svg_view && svg_choice < rio_svg_native::screen_count))
        new_view = true;
    if (new_view) {
        if (app_state.view.view)
            lv_obj_delete(app_state.view.view);
        app_state.view.svg_view = nullptr;
        app_state.view.view = nullptr;
        RioCallbacks c{rio_app_dispatch, nullptr,
                       [](const char *text, void *) { rio_app_set_chat_draft(text); }};
        if (svg_choice < rio_svg_native::screen_count) {
            app_state.view.svg_view =
                rio_svg_bridge::create(app_state.view.host, svg_choice, app_state.model, c);
            if (app_state.view.svg_view)
                app_state.view.view = rio_svg_bridge::root(app_state.view.svg_view);
        }
        if (app_state.view.view) {
        } else if (app_state.model.page == RIO_HOME)
            app_state.view.view = rio_home_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_TYPE)
            app_state.view.view = rio_chat_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ISLAND_SETTINGS)
            app_state.view.view = rio_island_settings_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_AGENT_SETTINGS || rio_agent_settings_shortcut(app_state.model))
            app_state.view.view = rio_agent_settings_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ONBOARDING)
            app_state.view.view = rio_onboarding_visual_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_TASKS)
            app_state.view.view = rio_tasks_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ATTACHMENTS)
            app_state.view.view = attachment_view(app_state.view.host);
        else if (app_state.model.page == RIO_APPROVAL_DETAIL)
            app_state.view.view = approval_view(app_state.view.host);
        else if (app_state.model.page == RIO_DOCUMENTS)
            app_state.view.view = rio_documents_create(app_state.view.host);
        else if (app_state.model.page == RIO_MINI_APPS)
            app_state.view.view = rio_miniapps_create(app_state.view.host);
        else
            app_state.view.view = rio_apps_create(app_state.view.host, &app_state.model, c);
        app_state.view.rendered = app_state.model.page;
        app_state.view.rendered_app = app_state.model.app;
    } else if (app_state.view.svg_view) {
        if (app_state.view.dirty)
            rio_svg_bridge::refresh(app_state.view.svg_view, app_state.model);
    } else if (app_state.model.page == RIO_DOCUMENTS) {
        rio_documents_refresh(app_state.view.view);
    } else if (app_state.model.page == RIO_MINI_APPS) {
        rio_miniapps_refresh(app_state.view.view);
    } else if (app_state.view.dirty) {
        if (app_state.model.page == RIO_HOME)
            rio_home_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_TYPE)
            rio_chat_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_ISLAND_SETTINGS)
            rio_island_settings_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_AGENT_SETTINGS || rio_agent_settings_shortcut(app_state.model))
            rio_agent_settings_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_ONBOARDING)
            rio_onboarding_visual_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_TASKS)
            rio_tasks_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page != RIO_ATTACHMENTS && app_state.model.page != RIO_APPROVAL_DETAIL)
            rio_apps_refresh(app_state.view.view, &app_state.model);
    }
    sync_notice_banner();
    sync_alert();
    app_state.view.dirty = false;
}
} // namespace rio_app_detail
