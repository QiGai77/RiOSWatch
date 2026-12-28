#pragma once
#include "rio_ui.h"
struct RioSmartIsland;
struct RioSmartState {bool visible,expanded;unsigned count;};
RioSmartIsland* rio_smart_island_create(lv_obj_t*,RioCallbacks,void(*)(void*),void*);
RioSmartState rio_smart_island_refresh(RioSmartIsland*,const RioModel*,bool task_present);
void rio_smart_island_destroy(RioSmartIsland*);
bool rio_smart_island_turn(RioSmartIsland*,int);
bool rio_smart_island_click(RioSmartIsland*);
lv_obj_t* rio_island_settings_create(lv_obj_t*,const RioModel*,RioCallbacks);
void rio_island_settings_refresh(lv_obj_t*,const RioModel*);
