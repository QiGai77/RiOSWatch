#pragma once
#include "rio_svg_live_apps_internal.h"
namespace rio_svg_live_apps {
void refresh_time(View *v, const RioModel &m);
void refresh_media(View *v, const RioModel &m);
void refresh_health(View *v, const RioModel &m);
void refresh_system(View *v, const RioModel &m);
}
