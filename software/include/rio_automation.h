#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {bool available;uint8_t schedules,hooks,pending;int32_t next_in_s;} RioAutomationSummary;
static inline bool rio_automation_valid(const RioAutomationSummary* a){
    return a&&a->available&&a->schedules<=16&&a->hooks<=16&&(unsigned)a->schedules+a->hooks<=16&&a->pending<=128
        &&((a->schedules==0&&a->next_in_s==-1)||(a->schedules>0&&a->next_in_s>=0));
}
