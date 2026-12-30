// Native view implementation, separated by responsibility.
#include "rio_svg_live_apps_internal.h"

namespace rio_svg_live_apps {
bool crown_turn(View *v, int delta) {
    if (!v || !delta)
        return false;
    switch (v->m.app) {
    case RIO_APP_ALARM:
    case RIO_APP_TIMER:
        for (int i = 0; i < std::min(12, std::abs(delta)); i++)
            handle(v, delta > 0 ? PLUS : MINUS);
        return true;
    case RIO_APP_WORKOUT:
        if (v->m.fitness.history_open) {
            handle(v, delta > 0 ? NEXT : PREV);
            return true;
        }
        return false;
    case RIO_APP_LOCAL_MUSIC:
        handle(v, delta > 0 ? NEXT : PREV);
        return true;
    default:
        return false;
    }
}

bool crown_click(View *v) {
    if (!v)
        return false;
    switch (v->m.app) {
    case RIO_APP_TIMER:
    case RIO_APP_ALARM:
    case RIO_APP_STOPWATCH:
    case RIO_APP_LOCAL_MUSIC:
    case RIO_APP_MUSIC:
    case RIO_APP_WEATHER:
        handle(v, TOGGLE);
        return true;
    default:
        return false;
    }
}

}
