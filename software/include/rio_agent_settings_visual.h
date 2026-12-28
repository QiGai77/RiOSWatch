#pragma once
#include "rio_ui.h"
// Board shortcuts open the same native source-style Settings subviews.
#ifdef __cplusplus
inline bool rio_agent_settings_shortcut(const RioModel& m){
 return m.device_profile==RIO_PROFILE_WAVESHARE_146&&m.page==RIO_APP_DETAIL&&
  (m.app==RIO_APP_CONNECTORS||m.app==RIO_APP_SKILLS||m.app==RIO_APP_AUTOMATIONS);
}
#endif
// Independent Agent settings navigation. Root routes page 30 / action 150;
// action 151 exits to the existing native Watch Settings app.
#ifdef __cplusplus
extern "C" {
#endif
lv_obj_t* rio_agent_settings_create(lv_obj_t*,const RioModel*,RioCallbacks);
void rio_agent_settings_refresh(lv_obj_t*,const RioModel*);
bool rio_agent_settings_back(lv_obj_t*);
bool rio_agent_settings_turn(lv_obj_t*,int delta);
bool rio_agent_settings_click(lv_obj_t*);
#ifdef __cplusplus
}
#endif
