#pragma once
#include "rio_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native, 466×466 onboarding. Non-backed selections are previews, not settings.
 * Dispatch contracts: 160 closes to home; 161 commits a supported accent (0..5). */
enum { RIO_ONBOARDING_PAGE = 40, RIO_ONBOARDING_CLOSE = 160, RIO_ONBOARDING_ACCENT = 161 };
lv_obj_t* rio_onboarding_visual_create(lv_obj_t* parent, const RioModel* model, RioCallbacks cb);
void rio_onboarding_visual_refresh(lv_obj_t* view, const RioModel* model);
bool rio_onboarding_visual_turn(lv_obj_t* view, int delta);
bool rio_onboarding_visual_click(lv_obj_t* view);
bool rio_onboarding_visual_back(lv_obj_t* view);

#ifdef __cplusplus
}
#endif
