#include "rio_ui.h"
// The task centre shares the exact home island; no duplicate legacy cards.
extern "C" lv_obj_t* rio_tasks_create(lv_obj_t* parent,const RioModel* model,RioCallbacks cb){
 return model?rio_home_create(parent,model,cb):nullptr;
}
extern "C" void rio_tasks_refresh(lv_obj_t* view,const RioModel* model){
 if(model)rio_home_refresh(view,model);
}
