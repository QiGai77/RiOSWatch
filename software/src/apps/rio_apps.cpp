// Native view implementation, separated by responsibility.
#include "rio_apps_internal.h"

namespace rio_apps_detail {
void destroy(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_DELETE)
        delete static_cast<AppView *>(lv_event_get_user_data(e));
}

}

using namespace rio_apps_detail;
extern "C" lv_obj_t *rio_apps_create(lv_obj_t *parent, const RioModel *m, RioCallbacks cb) {
    if (!parent || !m)
        return nullptr;
    auto *a = new (std::nothrow) AppView{};
    if (!a)
        return nullptr;
    a->cb = cb;
    a->view = box(parent, 0, 0, RIO_W, RIO_H, BG);
    lv_obj_set_user_data(a->view, a);
    lv_obj_add_event_cb(a->view, destroy, LV_EVENT_DELETE, a);
    build(a, m);
    update(a, m);
    return a->view;
}
extern "C" void rio_apps_refresh(lv_obj_t *view, const RioModel *m) {
    if (!view || !m)
        return;
    auto *a = static_cast<AppView *>(lv_obj_get_user_data(view));
    if (!a)
        return;
    const RioApp app = m->page == RIO_MUSIC ? RIO_APP_MUSIC : m->app;
    if (a->profile != m->device_profile || a->page != m->page ||
        (m->page == RIO_APPS &&
         a->gallery_group !=
             rio_launcher::catalog(m->device_profile, rio_local_view().count > 0).group(m->app_focus)) ||
        (m->page != RIO_APPS && a->app != app))
        build(a, m);
    update(a, m);
}
