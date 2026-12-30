#pragma once
// Private intent routing contract. Handlers cannot access the global AppState.
#include "rio_app_state.h"
namespace rio_app_detail {
void app_action(RioModel &model, ViewState &view, DailyState &daily, NoticeState &notices, uint32_t value);
void event_navigation(RioModel &model, ViewState &view, TaskState &tasks, DailyState &daily, Event e);
void event_tasks(RioModel &model, ViewState &view, TaskState &tasks, Event e);
void event_conversation(RioModel &model, ConnectionState &connection, Event e);
void event_media(RioModel &model, Event e);
void event_approval(RioModel &model, ViewState &view, TaskState &tasks, Event e);
void event_settings(RioModel &model, ViewState &view, ConnectionState &connection, NoticeState &notices, Event e);
void event_island(RioModel &model, DailyState &daily, Event e);
}
