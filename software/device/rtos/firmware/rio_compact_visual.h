#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
// Build-generated immutable visual data. Initialize once before any LVGL call.
// Failure leaves all descriptors unpublished and must abort board startup.
bool rio_compact_visual_init(void);
#ifdef __cplusplus
}
#endif
