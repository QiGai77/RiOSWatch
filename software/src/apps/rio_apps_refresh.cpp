// Native view implementation, separated by responsibility.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void update_primary_binding(AppView *a, bool ringing) {
    for (size_t i = 0; i < a->used; i++) {
        auto &b = a->binding[i];
        if (b.action == RIO_ACT_APP_ACTION && (b.value >> 16) == (uint32_t)a->app &&
            ((b.value & 0xFFFFu) == 1 || (b.value & 0xFFFFu) == 5))
            b.value = enc(a->app, ringing ? 5 : 1);
    }
}

void update(AppView *a, const RioModel *m) {
    text(a->clock, m->time[0] ? m->time : "--:--");
    if (a->page == RIO_APPS) {
        gallery_focus(a, m->app_focus);
        return;
    }
    switch (a->app) {
    case RIO_APP_CLOCK:
    case RIO_APP_TIMER:
    case RIO_APP_STOPWATCH:
    case RIO_APP_ALARM:
    case RIO_APP_WORLD_CLOCK:
    case RIO_APP_CALENDAR:
        refresh_time(a, m);
        break;
    case RIO_APP_MUSIC:
    case RIO_APP_NOTIFICATIONS:
    case RIO_APP_LOCAL_MUSIC:
    case RIO_APP_CAMERA:
    case RIO_APP_PHONE:
        refresh_media(a, m);
        break;
    case RIO_APP_LEVEL:
    case RIO_APP_NOISE:
    case RIO_APP_WORKOUT:
    case RIO_APP_HEALTH_HISTORY:
    case RIO_APP_HEALTH:
        refresh_health(a, m);
        break;
    case RIO_APP_SETTINGS:
    case RIO_APP_CALCULATOR:
    case RIO_APP_FLASHLIGHT:
    case RIO_APP_CONTROLS:
    case RIO_APP_BATTERY:
        refresh_system(a, m);
        break;
    case RIO_APP_WEATHER:
    case RIO_APP_AUTOMATIONS:
    case RIO_APP_SKILLS:
    case RIO_APP_CONNECTORS:
        refresh_agent(a, m);
        break;
    default:
        break;
    }
}

}
