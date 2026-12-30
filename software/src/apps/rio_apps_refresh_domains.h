#pragma once
#include "rio_apps_internal.h"
namespace rio_apps_detail {
void refresh_time(AppView *a, const RioModel *m);
void refresh_media(AppView *a, const RioModel *m);
void refresh_health(AppView *a, const RioModel *m);
void refresh_system(AppView *a, const RioModel *m);
void refresh_agent(AppView *a, const RioModel *m);
}
