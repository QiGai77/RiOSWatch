// Native view implementation, separated by responsibility.
#include "rio_svg_live_refresh_domains.h"

namespace rio_svg_live_apps {
void refresh(View *v, const RioModel &m) {
    if (!v)
        return;
    v->m = m;
    switch (m.app) {
    case RIO_APP_TIMER:
    case RIO_APP_ALARM:
    case RIO_APP_STOPWATCH:
    case RIO_APP_CALENDAR:
    case RIO_APP_WORLD_CLOCK:
        refresh_time(v, m);
        break;
    case RIO_APP_MUSIC:
    case RIO_APP_LOCAL_MUSIC:
    case RIO_APP_PHONE:
        refresh_media(v, m);
        break;
    case RIO_APP_HEALTH:
    case RIO_APP_NOISE:
    case RIO_APP_LEVEL:
    case RIO_APP_WORKOUT:
        refresh_health(v, m);
        break;
    case RIO_APP_WEATHER:
    case RIO_APP_BATTERY:
        refresh_system(v, m);
        break;
    default:
        break;
    }
}

}
