#pragma once
#include "rio_ui.h"
lv_obj_t* rio_fitness_view_create(lv_obj_t* parent,const RioModel*,RioCallbacks,bool workout);
void rio_fitness_view_refresh(lv_obj_t*,const RioModel*);
