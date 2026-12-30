#pragma once
#include "rio_ui.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint32_t id,task_id; bool is_image; char name[72]; uint32_t size_bytes; char mime[32]; } RioAttachment;
typedef void (*RioServiceHook)(RioAction,uint32_t,void*);
void rio_app_init(bool demo);
void rio_app_init_profile(bool demo,RioDeviceProfile profile);
bool rio_app_profile(const char* wire);
const RioModel* rio_app_model(void);
void rio_app_dispatch(RioAction action,uint32_t value,void* ctx);
void rio_app_tick(uint32_t elapsed_ms);
/* UI-thread edge-triggered request for an existing configured transport. */
bool rio_app_take_reconnect_request(void);
/* One-shot wake for a genuinely new authenticated, non-DND notice. UI task only. */
bool rio_app_take_notice_wake(void);
/* Optional owner-authorized adapter activity feeds; expiry and scope are enforced. */
bool rio_app_set_island_transfer_scoped(uint32_t epoch,const RioIslandTransfer*);
bool rio_app_set_island_navigation_scoped(uint32_t epoch,const RioIslandNavigation*);
void rio_app_set_clock(const char *hhmm,const char *date);
/* UTC seconds and offset are one coherent snapshot. Platform supplies civil time;
 * subsequent progression uses actual monotonic elapsed, not a fake hardware RTC. */
bool rio_app_set_utc_time(int64_t utc_seconds,int16_t utc_offset_minutes);
typedef struct { uint8_t volume,muted,alarm_enabled; uint16_t alarm_minutes; } RioLocalSettings;
RioLocalSettings rio_app_get_local_settings(void);
bool rio_app_set_local_settings(RioLocalSettings settings);
/* These routines are UI-task-only, including local sensor submissions.
 * Pass no callback-produced readings unless actually measured. */
RioDailySettings rio_app_get_daily_settings(void);
bool rio_app_set_daily_settings(RioDailySettings settings);
void rio_app_set_daily_capabilities(bool display_control,bool alert_output,bool storage,bool storage_error);
void rio_app_set_local_sensors(const RioLocalSensors* sample);
/* Owner-configured GPS availability, only requests a source while explicitly recording.
 * All app calls are UI-task-owned. Feed null to mark loss; no default position. */
void rio_app_set_gps_sources(uint8_t mask);
RioGpsSource rio_app_fitness_requested_gps(void);
uint32_t rio_app_fitness_requested_generation(void);
/* Asynchronous adapters must bind sample to exact current UI request generation. */
bool rio_app_submit_gps_fix_scoped(RioGpsSource source,uint32_t generation,const RioGpsFix* fix);
bool rio_app_submit_gps_fix(RioGpsSource source,const RioGpsFix* fix);
bool rio_app_fitness_submit_sleep(const RioSleepInterval* interval);
size_t rio_app_fitness_copy_route(RioRoutePoint* out,size_t capacity);
uint32_t rio_app_fitness_revision(void);
bool rio_app_fitness_encode(uint8_t* record,size_t size,uint32_t* revision);
bool rio_app_fitness_restore(const uint8_t* record,size_t size);
void rio_app_fitness_storage_status(bool available,bool error);
void rio_app_set_service(RioServiceHook hook,void* ctx,bool connected);
bool rio_app_replace_tasks(const RioTask* tasks,uint8_t count);
bool rio_app_set_attachments(const RioAttachment* entries,uint8_t count);
/* Scoped online service. Local adapter must map authenticated remote session to a
 * monotonic nonzero epoch per UI boot; reconnect MUST use a fresh epoch.
 * Task/attachment sequences are independently monotonic, nonzero. Service hook
 * executes on the UI thread: enqueue work; never block or execute inline.
 * ID space is nonzero uint32; new IDs in each epoch must never be reused. */
bool rio_app_set_service_session(RioServiceHook hook,void* ctx,bool connected,uint32_t epoch);
/* Only a trusted adapter may retain generic opted-in cues and bounded submitted
 * reminder replay identities (not their raw draft bytes) across transport loss and
 * reconnect to the same authenticated remote epoch/config. Never retain on sign-out,
 * credential or identity change. All other service data is cleared as before. */
bool rio_app_set_service_session_transport(RioServiceHook hook,void* ctx,bool connected,uint32_t epoch);
void rio_app_clear_offline_cues(void);
bool rio_app_replace_tasks_scoped(uint32_t epoch,uint32_t seq,const RioTask* tasks,uint8_t count);
bool rio_app_set_attachments_scoped(uint32_t epoch,uint32_t seq,const RioAttachment* entries,uint8_t count);
bool rio_app_set_watch_services_scoped(uint32_t epoch,uint32_t seq,const RioWatchServices* services);
bool rio_app_set_approval_scoped(uint32_t epoch,const RioApproval* p);
bool rio_app_approval_result(uint32_t epoch,uint32_t id,bool accepted);
bool rio_app_revoke_approval_scoped(uint32_t epoch,uint32_t id);
uint32_t rio_app_pending_request_id(uint32_t task_id);
bool rio_app_task_action_result(uint32_t epoch,uint32_t task_id,uint32_t request_id,bool accepted);
bool rio_app_task_action_unconfirmed(uint32_t epoch,uint32_t task_id,uint32_t request_id);
/* RGB565 native endian, exact size width*height*2, max 160x160. Copied only
 * into the currently requested, authorized task+image ID; no arbitrary path. */
uint32_t rio_app_preview_request_id(void);
uint8_t rio_app_preview_status(void); /* 0 none, 1 waiting, 2 ready, 3 unavailable */
bool rio_app_set_preview_rgb565(uint32_t epoch,uint32_t task_id,uint32_t attachment_id,uint32_t request_id,uint16_t width,uint16_t height,const uint8_t* bytes,uint32_t size_bytes);
bool rio_app_preview_failed(uint32_t epoch,uint32_t task_id,uint32_t attachment_id,uint32_t request_id);
bool rio_app_set_conversation_active(uint32_t epoch,bool active);
uint32_t rio_app_conversation_id(void);
bool rio_app_end_conversation_scoped(uint32_t epoch,uint32_t conversation_id);
bool rio_app_conversation_feedback(uint32_t epoch,uint32_t conversation_id,RioState state,const char* status,const char* transcript,bool speaking);
/* Text chat runs on the UI thread and shares the authenticated gateway session.
 * Replies never fabricate text: offline, provider and cancellation states are notices. */
/* Copies only current, authorized task attachment metadata for local UI. */
unsigned rio_app_copy_task_attachments(uint32_t task_id,RioAttachment* out,unsigned capacity);
void rio_app_set_chat_draft(const char* text);
bool rio_app_chat_send(void);
bool rio_app_chat_started_scoped(uint32_t epoch,uint32_t* turn);
bool rio_app_chat_reply_scoped(uint32_t epoch,uint32_t turn,bool ok,const char* text,const char* status);
bool rio_app_chat_abort_scoped(uint32_t epoch,const char* status);
bool rio_app_feedback_scoped(uint32_t epoch,RioState state,const char* status,const char* transcript,bool speaking);
void rio_app_feedback(RioState state,const char* status,const char* transcript,bool speaking);
void rio_app_set_battery(uint8_t value);
void rio_app_set_music(const char* track,const char* artist,bool playing);
void rio_app_input_crown_click(void);
void rio_app_input_crown_turn(int delta);
void rio_app_input_plus(void);
void rio_app_input_minus(void);
void rio_app_input_talk(bool pressed);
#ifdef __cplusplus
}
#endif
