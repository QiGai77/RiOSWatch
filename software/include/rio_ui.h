#pragma once
#include "lvgl.h"
#include "rio_daily.h"
#include "rio_fitness.h"
#include "rio_phone.h"
#include "rio_connectors.h"
#include "rio_skills.h"
#include "rio_automation.h"
#include "rio_offline_cues.h"
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RIO_W 466
#define RIO_H 466
#define RIO_MAX_TASKS 6
typedef enum { RIO_PROFILE_REFERENCE=0, RIO_PROFILE_WAVESHARE_146=1 } RioDeviceProfile;
typedef enum {RIO_HOME,RIO_TASKS,RIO_APPS,RIO_APP_DETAIL,RIO_ATTACHMENTS,RIO_MUSIC,RIO_APPROVAL_DETAIL,RIO_DOCUMENTS=20,RIO_MINI_APPS=21,RIO_TYPE=22,RIO_ISLAND_SETTINGS=23,RIO_AGENT_SETTINGS=30,RIO_ONBOARDING=40} RioPage;
typedef enum {RIO_IDLE,RIO_LISTENING,RIO_THINKING,RIO_SPEAKING,RIO_SEARCH,RIO_CODE,RIO_DOCUMENT,RIO_COMPUTER,RIO_PHONE,RIO_REMINDER,RIO_PLAYING,RIO_DONE,RIO_APPROVAL,RIO_OFFLINE} RioState;
typedef enum {RIO_TASK_RUNNING,RIO_TASK_PAUSED,RIO_TASK_WAITING,RIO_TASK_DONE,RIO_TASK_FAILED,RIO_TASK_CANCELLED} RioTaskState;
typedef enum {RIO_KIND_GENERAL,RIO_KIND_PCB,RIO_KIND_SCHEMATIC,RIO_KIND_CAD,RIO_KIND_PDF,RIO_KIND_WORD,RIO_KIND_SHEET,RIO_KIND_SLIDES,RIO_KIND_CODE,RIO_KIND_SEARCH,RIO_KIND_WEB,RIO_KIND_COMPUTER,RIO_KIND_PHONE,RIO_KIND_MUSIC,RIO_KIND_REMINDER,RIO_KIND_FILE,RIO_KIND_IMAGE,RIO_KIND_MESSAGE} RioTaskKind;
typedef enum {RIO_ACT_HOME,RIO_ACT_TASKS,RIO_ACT_APPS,RIO_ACT_DETAIL,RIO_ACT_SHOTS,RIO_ACT_FILES,RIO_ACT_SELECT_TASK,RIO_ACT_NEXT_TASK,RIO_ACT_PREV_TASK,RIO_ACT_CONTINUE,RIO_ACT_STOP,RIO_ACT_TALK_START,RIO_ACT_TALK_END,RIO_ACT_BACK,RIO_ACT_MUSIC,RIO_ACT_PLAY_PAUSE,RIO_ACT_TRACK_NEXT,RIO_ACT_TRACK_PREV,RIO_ACT_PLAYLIST,RIO_ACT_VOLUME_UP,RIO_ACT_VOLUME_DOWN,RIO_ACT_APP_ACTION,RIO_ACT_APPROVAL_VIEW,RIO_ACT_APPROVE,RIO_ACT_REJECT,RIO_ACT_OPEN_ATTACHMENT,RIO_ACT_NOTIFICATION_READ,RIO_ACT_TRACK_SELECT,RIO_ACT_DOCUMENT_REQUEST=100,RIO_ACT_PHONE_ANSWER=111,RIO_ACT_PHONE_HANGUP=112,RIO_ACT_CHAT=113,RIO_ACT_CHAT_SEND=114,RIO_ACT_GALLERY_FOCUS=115,RIO_ACT_APPROVE_CONFIRM=116,RIO_ACT_APPROVAL_SCOPE=117,RIO_ACT_RECONNECT=118,RIO_ACT_ISLAND_REJECT=119,RIO_ACT_TASK_RETRY_DRAFT=120,RIO_ACT_ISLAND_SETTINGS=121,RIO_ACT_ISLAND_PREF=122,RIO_ACT_ISLAND_ANSWER=123,RIO_ACT_ISLAND_HANGUP=124,RIO_ACT_ISLAND_SNOOZE=125,RIO_ACT_ISLAND_NOTIFICATION_DRAFT=126,RIO_ACT_AGENT_SETTINGS=150,RIO_ACT_WATCH_SETTINGS=151,RIO_ACT_ONBOARDING_DONE=160,RIO_ACT_ONBOARDING_ACCENT=161,RIO_ACT_OPEN_ONBOARDING=162,RIO_ACT_ONBOARDING_PREF=163,RIO_ACT_PROFILE_SYNC=164,RIO_ACT_MODEL_RESET=165,RIO_ACT_TOGGLE_DND=166,RIO_ACT_ISLAND_CONTROL=170} RioAction;
typedef enum {RIO_APP_CLOCK,RIO_APP_WEATHER,RIO_APP_CALENDAR,RIO_APP_ALARM,RIO_APP_TIMER,RIO_APP_STOPWATCH,RIO_APP_MUSIC,RIO_APP_SETTINGS,RIO_APP_BATTERY,RIO_APP_WORLD_CLOCK,RIO_APP_NOTIFICATIONS,RIO_APP_LEVEL,RIO_APP_NOISE,RIO_APP_CAMERA,RIO_APP_ABOUT,RIO_APP_CALCULATOR=15,RIO_APP_FLASHLIGHT=16,RIO_APP_CONTROLS=17,RIO_APP_HEALTH=18,RIO_APP_FILES=19,RIO_APP_WORKOUT=20,RIO_APP_HEALTH_HISTORY=21,RIO_APP_MINI_APPS=22,RIO_APP_PHONE=23,RIO_APP_LOCAL_MUSIC=24,RIO_APP_CONNECTORS=25,RIO_APP_SKILLS=26,RIO_APP_AUTOMATIONS=27} RioApp;
typedef struct {
 uint32_t id; RioTaskKind kind; RioTaskState state; int progress; /* -1 is indeterminate, 0..100 measured */
 char title[64],subtitle[96]; uint8_t shots,files; bool can_resume,can_stop; uint8_t pending; /* local: 0 none, 1 resume, 2 stop; ignore inbound */
 bool outcome_unconfirmed; /* terminal compatibility state is FAILED, outcome is not proven */
} RioTask;
typedef struct {uint32_t id,task_id,expires_in_ms; char action[40],scope[96];uint8_t agent_step;} RioApproval;
#define RIO_MAX_NOTIFICATIONS 8
#define RIO_MAX_TRACKS 8
typedef enum {RIO_DATA_UNAVAILABLE=0,RIO_DATA_AVAILABLE,RIO_DATA_STALE} RioDataStatus;
typedef struct {RioDataStatus status;float value;} RioServiceNumber;
#define RIO_WEATHER_HOURS 5
typedef struct {int64_t utc_seconds;float temperature_c;int16_t weather_code;} RioWeatherHour;
typedef struct {RioDataStatus status;char location[64],description[96];float temperature_c;int16_t weather_code;uint8_t hourly_count;RioWeatherHour hourly[RIO_WEATHER_HOURS];bool offset_valid;int16_t local_offset_minutes;int64_t sunrise_at,sunset_at;} RioWeather;
typedef struct {uint32_t id;bool read;char app[48],title[80],body[160],received_at[32]; char offline_key[33];uint64_t wake_identity;} RioNotification;
typedef struct {uint32_t id,duration_ms;char title[64],artist[64];} RioTrack;
#define RIO_MAX_EVENTS 4
typedef struct {char title[80];int64_t starts_at,ends_at;} RioCalendarEvent;
#define RIO_AGENT_MEMORY_ROWS 5
#define RIO_AGENT_SCHEDULE_ROWS 4
typedef struct {char key[48],kind[24];} RioAgentMemoryRow;
typedef struct {char title[64],kind[16];bool enabled;int64_t due;} RioAgentScheduleRow;
typedef struct {
 bool available,memory_available,provider_ready,latency_valid,quiet_available,quiet_enabled;uint16_t quiet_start,quiet_end;int16_t quiet_offset;
 uint32_t memory_count,provider_calls,local_calls,token_reports,reported_tokens,last_provider_ms,gateway_latency_ms,readonly_auto_count;
 char model[64],voice[12];uint8_t memory_rows,schedule_rows;RioAgentMemoryRow memory[RIO_AGENT_MEMORY_ROWS];RioAgentScheduleRow schedules[RIO_AGENT_SCHEDULE_ROWS];
} RioAgentOverview;
typedef struct {
 RioWeather weather;RioDataStatus notifications_status,music_status;
 uint16_t unread;uint8_t notification_count,playlist_count;
 RioNotification notifications[RIO_MAX_NOTIFICATIONS];
 RioServiceNumber battery_pct,charging,accel_x_g,accel_y_g,accel_z_g,noise_dbfs;
 bool music_playing;uint8_t music_volume;bool music_selected_valid;
 RioTrack music_selected,playlist[RIO_MAX_TRACKS];int64_t music_position_ms;
 RioDataStatus calendar_status;uint8_t calendar_count;RioCalendarEvent calendar[RIO_MAX_EVENTS];
 RioPhoneStatus phone;
 RioConnectorStatus connectors[RIO_CONNECTOR_COUNT];
 RioSkillsSummary skills;
 RioAutomationSummary automations;
 RioOfflinePlan offline_cues;
 RioAgentOverview agent;
} RioWatchServices;
#define RIO_MAX_CHAT_MESSAGES 24
#define RIO_CHAT_TEXT 256
typedef enum {RIO_CHAT_USER=0,RIO_CHAT_RIO=1,RIO_CHAT_NOTICE=2} RioChatRole;
typedef struct {RioChatRole role;char text[RIO_CHAT_TEXT];} RioChatMessage;
typedef struct {bool valid;uint32_t id,ttl_ms;char title[64],subtitle[64];int16_t progress;} RioIslandTransfer;
typedef struct {bool valid;uint32_t id,ttl_ms;char instruction[64],street[64];uint32_t distance_m;} RioIslandNavigation;
enum {RIO_ISLAND_MUSIC=1,RIO_ISLAND_TASKS=2,RIO_ISLAND_TIMERS=4,RIO_ISLAND_WORKOUT=8,RIO_ISLAND_NOTICES=16,RIO_ISLAND_DEFAULT=15};
typedef struct {
 RioPage page; RioState state; bool demo, online, muted, playing, speech_active;
 RioDeviceProfile device_profile;
 bool alarm_ringing,timer_ringing,offline_ringing; uint8_t offline_cue_count; bool civil_time_valid; int64_t utc_seconds; int16_t utc_offset_minutes; uint8_t battery,volume; char time[12], date[32],status[96],transcript[192],track[64],artist[64];
 uint8_t island_mask;bool onboarding_done,profile_configured,profile_pending_sync;uint8_t ui_language,ui_name,ui_persona,ui_tone,ui_voice;RioIslandTransfer island_transfer;RioIslandNavigation island_navigation;
 RioTask tasks[RIO_MAX_TASKS]; uint8_t task_count; uint32_t selected_task; bool task_detail_open; uint8_t app_focus;
 uint32_t service_epoch,watch_services_seq;RioWatchServices watch_services; RioApproval approval; bool approval_valid,approval_decision_pending,conversation_active;
 RioCalc calc; RioLocalSensors local_sensors; RioFitnessView fitness; bool flashlight,dnd,calendar_agenda,display_control_available,alert_output_available,prefs_storage_available,prefs_storage_error; uint8_t brightness;
 RioApp app; uint16_t timer_seconds, timer_total_seconds, alarm_minutes; bool alarm_enabled, timer_running, timer_active, stopwatch_running; uint32_t stopwatch_seconds;uint8_t stopwatch_centi,stopwatch_lap_count;uint32_t stopwatch_laps[5],stopwatch_lap_base;
 RioChatMessage chat[RIO_MAX_CHAT_MESSAGES];uint8_t chat_count;bool chat_busy,profile_busy;char chat_model[96],chat_base[180],chat_style[64];uint32_t chat_turn,chat_session_revision,profile_action_request_id,profile_action_origin_epoch;char chat_draft[513],chat_outgoing[513],chat_status[96];
} RioModel;
typedef void (*RioDispatch)(RioAction action, uint32_t value, void *ctx);
typedef struct {RioDispatch dispatch;void* ctx;void (*chat_draft)(const char*,void*);} RioCallbacks;
const lv_image_dsc_t* rio_seed_image_src(void);
/* Set a view up on parent, then refresh on the UI thread. The parent is managed by root.
 * view objects are never used again after parent deletion; clear any external timers on delete. */
lv_obj_t* rio_home_create(lv_obj_t *parent,const RioModel *model,RioCallbacks callbacks);
void rio_home_refresh(lv_obj_t* view,const RioModel* model);
bool rio_home_island_turn(lv_obj_t*,int);
bool rio_home_island_click(lv_obj_t*);
bool rio_home_smart_visible(lv_obj_t*);
lv_obj_t* rio_tasks_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks);
void rio_tasks_refresh(lv_obj_t* view,const RioModel* model);
lv_obj_t* rio_apps_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks);
void rio_apps_refresh(lv_obj_t* view,const RioModel* model);
lv_obj_t* rio_chat_create(lv_obj_t* parent,const RioModel* model,RioCallbacks callbacks);
void rio_chat_refresh(lv_obj_t* view,const RioModel* model);
void rio_chat_scroll(lv_obj_t* view,int delta);
void rio_chat_focus_input(lv_obj_t* view);
#ifdef __cplusplus
}
#endif
