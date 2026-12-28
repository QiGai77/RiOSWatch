#pragma once
#include "rio_ui.h"
// The same island runs on the AI homepage and the Tasks entry point.
struct RioIsland;
struct RioIslandState {bool visible,expanded,working,approval;unsigned active,failed;};
RioIsland* rio_island_create(lv_obj_t* parent,RioCallbacks cb,void(*changed)(void*),void* ctx);
RioIslandState rio_island_refresh(RioIsland*,const RioModel*);
void rio_island_toggle(RioIsland*);
void rio_island_hide(RioIsland*);
void rio_island_destroy(RioIsland*);
